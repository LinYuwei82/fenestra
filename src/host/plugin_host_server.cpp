#include "host/plugin_host_server.h"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "fns/kernel/log.h"
#include "fns/kernel/plugin_install.h"
#include "fns/kernel/plugin_protocol.h"
#include "host/plugin_host_slot.h"

namespace fns::kernel::host_detail {
namespace {

using fns::ipc::FrameType;
using fns::kernel::CommandState;
using fns::kernel::Result;

// 热重载/安装前等待旧插件命令全部结束的上限。
constexpr int kReloadDrainTimeoutMs = 5000;

std::uint32_t current_pid() {
#if defined(_WIN32)
    return static_cast<std::uint32_t>(_getpid());
#else
    return static_cast<std::uint32_t>(getpid());
#endif
}

}  // namespace

// 宿主侧协议输出：多个工作线程可能同时回包，写入串行化。
struct PluginHostServer::Writer {
    explicit Writer(detail::HostTransport& transport) : transport_(transport) {}

    bool send(FrameType type, std::uint32_t id, std::string_view method, std::string_view payload) {
        const auto bytes = detail::encode_frame(type, id, method, payload);
        if (bytes.size() < fns::ipc::kHeaderSize) {
            return false;
        }
        std::lock_guard lock(mutex_);
        return transport_.write_all(bytes);
    }

    detail::HostTransport& transport_;
    std::mutex mutex_;
};

PluginHostServer::PluginHostServer(detail::HostTransport& transport, int heartbeat_ms)
    : transport_(transport),
      writer_(std::make_unique<Writer>(transport)),
      heartbeat_ms_(heartbeat_ms) {}

PluginHostServer::~PluginHostServer() = default;

int PluginHostServer::run() {
    const PluginHostHello hello{kPluginHostProtocolVersion, kPluginAbiVersion, current_pid()};
    if (!writer_->send(FrameType::Hello, 0, kPluginHostHelloMethod, encode_plugin_hello(hello))) {
        return 1;
    }

    // 心跳独立于命令调度：即使工作线程被长命令占用，主进程仍能判断宿主存活。
    std::jthread heartbeat;
    if (heartbeat_ms_ > 0) {
        heartbeat = std::jthread([this](std::stop_token token) {
            std::mutex mutex;
            std::condition_variable_any cv;
            std::unique_lock lock(mutex);
            while (!token.stop_requested()) {
                if (cv.wait_for(lock, token, std::chrono::milliseconds(heartbeat_ms_),
                                [] { return false; })) {
                    break;
                }
                if (token.stop_requested()) {
                    break;
                }
                (void)writer_->send(FrameType::Event, 0, kPluginHostPingMethod, {});
            }
        });
    }

    std::array<std::byte, 64 * 1024> buffer{};
    for (;;) {
        const std::ptrdiff_t received = transport_.read(buffer);
        if (received <= 0) {
            break;
        }
        reader_.append(std::span<const std::byte>(buffer.data(), static_cast<std::size_t>(received)));
        bool keep_running = true;
        for (;;) {
            auto frame = reader_.next();
            if (!frame) {
                break;
            }
            keep_running = handle(*frame);
            if (!keep_running) {
                break;
            }
        }
        if (!keep_running || reader_.failed()) {
            break;
        }
    }
    if (heartbeat.joinable()) {
        heartbeat.request_stop();
        heartbeat.join();
    }
    // 先停线程池并等待运行中的处理器返回，再卸载插件代码。
    executor_.stop();
    plugin_.reset();
    registry_.reset();
    return 0;
}

bool PluginHostServer::handle(const detail::OwnedFrame& frame) {
    switch (frame.type) {
        case FrameType::Hello:
            return handle_hello(frame);
        case FrameType::Invoke:
            return handle_invoke(frame);
        case FrameType::Cancel:
            (void)executor_.cancel(frame.id);
            return true;
        case FrameType::Response:
        case FrameType::Event:
        case FrameType::Error:
            // 宿主不处理主进程主动发来的回包/事件，忽略以保持前向兼容。
            return true;
    }
    return true;
}

bool PluginHostServer::handle_hello(const detail::OwnedFrame& frame) {
    const std::string_view method(frame.method);
    if (method != kPluginHostReadyMethod) {
        return true;
    }
    const auto ready = parse_plugin_hello(frame.payload);
    if (!ready || ready->protocol != kPluginHostProtocolVersion) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "protocol_mismatch");
        return false;
    }
    ready_ = true;
    return true;
}

bool PluginHostServer::handle_invoke(const detail::OwnedFrame& frame) {
    const std::string_view method(frame.method);
    if (method == kPluginHostLoadMethod) {
        return handle_load(frame);
    }
    if (method == kPluginHostReloadMethod) {
        return handle_reload(frame);
    }
    if (method == kPluginHostInstallMethod) {
        return handle_install(frame);
    }
    if (!ready_) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "not_ready");
        return true;
    }
    const CommandDescriptor* descriptor =
        registry_ != nullptr ? registry_->find(frame.method) : nullptr;
    if (descriptor == nullptr || !plugin_) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "not_found");
        return true;
    }
    const std::string name = frame.method;
    std::string payload = frame.payload;
    const std::uint32_t request_id = frame.id;
    // interactive 命令与内核 IPC 桥同一豁免语义：不设超时截止。
    const int timeout_ms = descriptor->interactive ? 0 : descriptor->timeout_ms;
    const bool serial = descriptor->serial;
    executor_.submit(
        request_id, name,
        [this, name, payload = std::move(payload)](std::stop_token cancel) -> CommandResult {
            return registry_ != nullptr ? registry_->invoke(name, payload, std::nullopt, cancel)
                                        : CommandResult(std::unexpected(Status::Failed));
        },
        timeout_ms, serial,
        [this](std::uint32_t id, CommandState state, std::string_view outcome) {
            send_outcome(id, state, outcome);
        });
    return true;
}

bool PluginHostServer::handle_load(const detail::OwnedFrame& frame) {
    if (plugin_) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "already_loaded");
        return true;
    }
    const auto request = parse_plugin_load(frame.payload);
    if (!request) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "bad_load_request");
        return true;
    }
    LoadedPluginSlot slot;
    std::string error;
    if (!prepare_plugin_slot(*request, slot, error)) {
        (void)writer_->send(FrameType::Error, frame.id, {}, error);
        return true;
    }
    plugin_ = std::move(slot.plugin);
    registry_ = std::move(slot.registry);
    log_info("plugin loaded",
             "{\"plugin\":\"" + json_escape(request->plugin.string()) + "\",\"name\":\"" +
                 json_escape(slot.result.name) + "\",\"version\":\"" +
                 json_escape(slot.result.version) + "\",\"commands\":" +
                 std::to_string(slot.result.commands.size()) + "}");
    (void)writer_->send(FrameType::Response, frame.id, {},
                        encode_plugin_load_result(slot.result));
    return true;
}

// 热重载：新实例在独立注册表中完整就绪、且旧命令全部结束后才原子替换。
bool PluginHostServer::handle_reload(const detail::OwnedFrame& frame) {
    if (!plugin_ || registry_ == nullptr) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "not_loaded");
        return true;
    }
    const auto request = parse_plugin_load(frame.payload);
    if (!request) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "bad_reload_request");
        return true;
    }
    LoadedPluginSlot slot;
    std::string error;
    if (!prepare_plugin_slot(*request, slot, error)) {
        (void)writer_->send(FrameType::Error, frame.id, {}, error);
        return true;
    }
    if (!executor_.wait_idle(std::chrono::milliseconds(kReloadDrainTimeoutMs))) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "busy: commands still running");
        return true;
    }
    // 旧插件先于旧注册表销毁：析构时仍能安全摘除注册项。
    auto old_plugin = std::move(plugin_);
    auto old_registry = std::move(registry_);
    plugin_ = std::move(slot.plugin);
    registry_ = std::move(slot.registry);
    old_plugin.reset();
    old_registry.reset();
    log_info("plugin reloaded",
             "{\"plugin\":\"" + json_escape(request->plugin.string()) + "\",\"name\":\"" +
                 json_escape(slot.result.name) + "\",\"version\":\"" +
                 json_escape(slot.result.version) + "\",\"commands\":" +
                 std::to_string(slot.result.commands.size()) + "}");
    (void)writer_->send(FrameType::Response, frame.id, {},
                        encode_plugin_load_result(slot.result));
    return true;
}

// 磁盘安装：卸载旧插件释放文件锁 → 原子替换 → 加载新版本；失败恢复旧文件与旧插件。
bool PluginHostServer::handle_install(const detail::OwnedFrame& frame) {
    if (!plugin_ || registry_ == nullptr) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "not_loaded");
        return true;
    }
    const auto request = parse_plugin_install(frame.payload);
    if (!request) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "bad_install_request");
        return true;
    }
    std::error_code ec;
    if (!std::filesystem::equivalent(request->load.plugin, plugin_->path(), ec)) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "target_mismatch");
        return true;
    }
    if (!executor_.wait_idle(std::chrono::milliseconds(kReloadDrainTimeoutMs))) {
        (void)writer_->send(FrameType::Error, frame.id, {}, "busy: commands still running");
        return true;
    }

    const std::filesystem::path target = plugin_->path();
    // Windows 下已映射的 DLL 无法替换：先完全卸载当前插件。
    plugin_.reset();
    registry_.reset();

    PluginInstallOptions install;
    install.source = request->source;
    install.target = target;
    install.signature.policy = request->load.signature_policy;
    install.signature.public_key_hex = request->load.public_key;
    const auto installed = install_plugin(install);

    auto restore_old = [&](std::string& message) {
        LoadedPluginSlot old_slot;
        std::string ignored;
        if (prepare_plugin_slot(request->load, old_slot, ignored)) {
            plugin_ = std::move(old_slot.plugin);
            registry_ = std::move(old_slot.registry);
        } else {
            message += "; 旧插件恢复失败: " + ignored;
        }
    };

    if (!installed.ok()) {
        std::string message = "install_failed: " + installed.message;
        restore_old(message);
        (void)writer_->send(FrameType::Error, frame.id, {}, message);
        return true;
    }

    LoadedPluginSlot slot;
    std::string error;
    if (!prepare_plugin_slot(request->load, slot, error)) {
        rollback_plugin_install(installed);
        std::string message = "install_load_failed: " + error;
        restore_old(message);
        (void)writer_->send(FrameType::Error, frame.id, {}, message);
        return true;
    }
    finalize_plugin_install(installed);
    plugin_ = std::move(slot.plugin);
    registry_ = std::move(slot.registry);
    log_info("plugin installed",
             "{\"plugin\":\"" + json_escape(target.string()) + "\",\"name\":\"" +
                 json_escape(slot.result.name) + "\",\"version\":\"" +
                 json_escape(slot.result.version) + "\",\"commands\":" +
                 std::to_string(slot.result.commands.size()) + "}");
    (void)writer_->send(FrameType::Response, frame.id, {},
                        encode_plugin_load_result(slot.result));
    return true;
}

void PluginHostServer::send_outcome(std::uint32_t id, CommandState state,
                                    std::string_view outcome) {
    switch (state) {
        case CommandState::Responded:
            (void)writer_->send(FrameType::Response, id, {}, outcome);
            break;
        case CommandState::Failed:
            (void)writer_->send(FrameType::Error, id, {}, outcome);
            break;
        case CommandState::Cancelled:
            (void)writer_->send(FrameType::Error, id, {}, "cancelled");
            break;
        case CommandState::TimedOut:
            (void)writer_->send(FrameType::Error, id, {}, "timed_out");
            break;
        case CommandState::Pending:
        case CommandState::Running:
            break;
    }
}

}  // namespace fns::kernel::host_detail
