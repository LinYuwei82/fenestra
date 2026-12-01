// 插件宿主进程入口：从标准输入输出读写协议帧，进程内加载插件并执行命令。
// 插件崩溃只会结束本进程，主进程通过通道 EOF 感知并转为错误。

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <process.h>
#include <cstdlib>
#else
#include <unistd.h>
#endif

#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
#include "fns/kernel/plugin.h"
#include "fns/kernel/plugin_protocol.h"
#include "fns/kernel/plugin_signature.h"
#include "kernel/plugin_host_io.h"
#include "kernel/plugin_host_transport.h"

namespace {

using fns::ipc::FrameType;
using fns::kernel::CommandDescriptor;
using fns::kernel::CommandExecutor;
using fns::kernel::CommandRegistry;
using fns::kernel::CommandState;
using fns::kernel::Plugin;
using fns::kernel::PluginCommandInfo;
using fns::kernel::PluginHostHello;
using fns::kernel::PluginHostLoadRequest;
using fns::kernel::PluginSignatureOptions;
using fns::kernel::Result;

std::uint32_t current_pid() {
#if defined(_WIN32)
    return static_cast<std::uint32_t>(_getpid());
#else
    return static_cast<std::uint32_t>(getpid());
#endif
}

// 宿主侧协议输出：多个工作线程可能同时回包，写入串行化。
class FrameWriter {
   public:
    explicit FrameWriter(fns::kernel::detail::HostTransport& transport) : transport_(transport) {}

    bool send(FrameType type, std::uint32_t id, std::string_view method, std::string_view payload) {
        const auto bytes = fns::kernel::detail::encode_frame(type, id, method, payload);
        if (bytes.size() < fns::ipc::kHeaderSize) {
            return false;
        }
        std::lock_guard lock(mutex_);
        return transport_.write_all(bytes);
    }

   private:
    fns::kernel::detail::HostTransport& transport_;
    std::mutex mutex_;
};

// 单插件宿主：只接受一次 host.load，后续 Invoke 转发到本地注册表。
class PluginHostServer {
   public:
    explicit PluginHostServer(fns::kernel::detail::HostTransport& transport)
        : transport_(transport), writer_(transport) {}

    int run() {
        const PluginHostHello hello{fns::kernel::kPluginHostProtocolVersion,
                                    fns::kernel::kPluginAbiVersion, current_pid()};
        if (!writer_.send(FrameType::Hello, 0, fns::kernel::kPluginHostHelloMethod,
                          fns::kernel::encode_plugin_hello(hello))) {
            return 1;
        }

        std::array<std::byte, 64 * 1024> buffer{};
        for (;;) {
            const std::ptrdiff_t received = transport_.read(buffer);
            if (received <= 0) {
                break;
            }
            reader_.append(
                std::span<const std::byte>(buffer.data(), static_cast<std::size_t>(received)));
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
        // 先卸载插件（摘除本地命令），再停止线程池。
        plugin_.reset();
        executor_.stop();
        return 0;
    }

   private:
    bool handle(const fns::kernel::detail::OwnedFrame& frame) {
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

    bool handle_hello(const fns::kernel::detail::OwnedFrame& frame) {
        const std::string_view method(frame.method);
        if (method != fns::kernel::kPluginHostReadyMethod) {
            return true;
        }
        const auto ready = fns::kernel::parse_plugin_hello(frame.payload);
        if (!ready || ready->protocol != fns::kernel::kPluginHostProtocolVersion) {
            (void)writer_.send(FrameType::Error, frame.id, {}, "protocol_mismatch");
            return false;
        }
        ready_ = true;
        return true;
    }

    bool handle_invoke(const fns::kernel::detail::OwnedFrame& frame) {
        const std::string_view method(frame.method);
        if (method == fns::kernel::kPluginHostLoadMethod) {
            return handle_load(frame);
        }
        if (!ready_) {
            (void)writer_.send(FrameType::Error, frame.id, {}, "not_ready");
            return true;
        }
        const CommandDescriptor* descriptor = registry_.find(frame.method);
        if (descriptor == nullptr || !plugin_) {
            (void)writer_.send(FrameType::Error, frame.id, {}, "not_found");
            return true;
        }
        const std::string name = frame.method;
        std::string payload = frame.payload;
        const std::uint32_t request_id = frame.id;
        const int timeout_ms = descriptor->timeout_ms;
        const bool serial = descriptor->serial;
        executor_.submit(
            request_id, name,
            [this, name, payload = std::move(payload)]() -> Result<std::string> {
                return registry_.invoke(name, payload);
            },
            timeout_ms, serial,
            [this](std::uint32_t id, CommandState state, std::string_view outcome) {
                send_outcome(id, state, outcome);
            });
        return true;
    }

    bool handle_load(const fns::kernel::detail::OwnedFrame& frame) {
        if (plugin_) {
            (void)writer_.send(FrameType::Error, frame.id, {}, "already_loaded");
            return true;
        }
        const auto request = fns::kernel::parse_plugin_load(frame.payload);
        if (!request) {
            (void)writer_.send(FrameType::Error, frame.id, {}, "bad_load_request");
            return true;
        }
        // 验签在 dlopen 之前完成：未通过策略时插件代码不会进入本进程。
        PluginSignatureOptions signature;
        signature.policy = request->signature_policy;
        signature.public_key_hex = request->public_key;
        const auto check = fns::kernel::verify_plugin_signature(request->plugin, signature);
        if (!check.ok()) {
            (void)writer_.send(FrameType::Error, frame.id, {},
                               "signature_failed: " + check.message);
            return true;
        }

        std::string error;
        auto loaded = Plugin::open(request->plugin, error);
        if (!loaded) {
            (void)writer_.send(FrameType::Error, frame.id, {}, "load_failed: " + error);
            return true;
        }
        Plugin::AttachOptions options;
        options.command_timeout_ms = request->command_timeout_ms;
        options.serial = request->serial;
        if (!loaded->attach(registry_, error, options)) {
            (void)writer_.send(FrameType::Error, frame.id, {}, "attach_failed: " + error);
            return true;
        }
        std::vector<PluginCommandInfo> commands;
        commands.reserve(loaded->registered_commands().size());
        for (const auto& command : loaded->registered_commands()) {
            commands.push_back({command.name, command.capability});
        }
        plugin_ = std::move(loaded);
        (void)writer_.send(FrameType::Response, frame.id, {},
                           fns::kernel::encode_plugin_commands(commands));
        return true;
    }

    void send_outcome(std::uint32_t id, CommandState state, std::string_view outcome) {
        switch (state) {
            case CommandState::Responded:
                (void)writer_.send(FrameType::Response, id, {}, outcome);
                break;
            case CommandState::Failed:
                (void)writer_.send(FrameType::Error, id, {}, outcome);
                break;
            case CommandState::Cancelled:
                (void)writer_.send(FrameType::Error, id, {}, "cancelled");
                break;
            case CommandState::TimedOut:
                (void)writer_.send(FrameType::Error, id, {}, "timed_out");
                break;
            case CommandState::Pending:
            case CommandState::Running:
                break;
        }
    }

    fns::kernel::detail::HostTransport& transport_;
    FrameWriter writer_;
    fns::kernel::detail::FrameReader reader_;
    CommandRegistry registry_;
    CommandExecutor executor_{2};
    std::unique_ptr<Plugin> plugin_;
    bool ready_ = false;
};

int serve() {
#if defined(_WIN32)
    // 宿主是无界面进程：崩溃时不弹窗、不进入 WER 交互流程。
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    auto transport = fns::kernel::detail::make_stdio_transport();
    if (!transport) {
        return 1;
    }
    PluginHostServer server(*transport);
    return server.run();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2 || std::string_view(argv[1]) != "--fns-plugin-host") {
        std::fprintf(stderr, "fns_plugin_host: internal plugin host process\n");
        return 2;
    }
    return serve();
}
