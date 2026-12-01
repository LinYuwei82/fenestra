#include "fns/kernel/plugin_host.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "fns/kernel/status.h"
#include "plugin_host_io.h"
#include "plugin_host_transport.h"

namespace fns::kernel {
namespace {

Status status_from_error_code(std::string_view code) {
    if (code == "not_found") {
        return Status::NotFound;
    }
    if (code == "forbidden") {
        return Status::Forbidden;
    }
    if (code == "invalid_argument") {
        return Status::InvalidArgument;
    }
    if (code == "not_supported") {
        return Status::NotSupported;
    }
    return Status::Failed;
}

}  // namespace

struct PluginHostProcess::Impl {
    struct Pending {
        bool done = false;
        ipc::FrameType type{};
        std::string method;
        std::string payload;
    };

    struct Reply {
        ipc::FrameType type{};
        std::string method;
        std::string payload;
    };

    explicit Impl(std::unique_ptr<detail::HostTransport> transport)
        : transport_(std::move(transport)) {}

    ~Impl() { shutdown(); }

    // 拉起宿主、握手并加载插件；失败返回 nullptr 并填充 error。
    static std::shared_ptr<Impl> connect(const PluginHostOptions& options, std::string& error) {
        if (options.executable.empty()) {
            error = "plugin host executable is empty";
            return nullptr;
        }
        if (options.plugin.empty()) {
            error = "plugin path is empty";
            return nullptr;
        }
        auto transport = detail::spawn_host_process(options.executable, error);
        if (!transport) {
            return nullptr;
        }
        auto impl = std::make_shared<Impl>(std::move(transport));
        impl->command_timeout_ms_ = options.attach.command_timeout_ms;
        impl->serial_ = options.attach.serial;
        impl->start();

        std::string failure;
        {
            std::unique_lock lock(impl->mutex_);
            const bool completed = impl->cv_.wait_for(lock, options.startup_timeout, [&] {
                return impl->hello_received_ || !impl->alive_.load();
            });
            if (!completed || !impl->hello_received_) {
                failure = "plugin host did not complete handshake";
            } else if (impl->hello_.protocol != kPluginHostProtocolVersion) {
                failure = "plugin host protocol mismatch";
            } else if (impl->hello_.abi != kPluginAbiVersion) {
                failure = "plugin host ABI mismatch";
            }
        }
        if (!failure.empty()) {
            impl->shutdown();
            error = std::move(failure);
            return nullptr;
        }

        // 主进程自身 pid 对宿主无意义，填 0 保持字段完整。
        const PluginHostHello ready{kPluginHostProtocolVersion, kPluginAbiVersion, 0};
        if (!impl->send(ipc::FrameType::Hello, 0, kPluginHostReadyMethod,
                        encode_plugin_hello(ready))) {
            impl->shutdown();
            error = "cannot send host ready";
            return nullptr;
        }

        PluginHostLoadRequest load;
        load.command_timeout_ms = options.attach.command_timeout_ms;
        load.serial = options.attach.serial;
        load.signature_policy = options.signature.policy;
        load.public_key = options.signature.public_key_hex;
        load.plugin = options.plugin;
        const int startup_ms = static_cast<int>(options.startup_timeout.count());
        const auto reply = impl->request(ipc::FrameType::Invoke, kPluginHostLoadMethod,
                                         encode_plugin_load(load), startup_ms);
        if (!reply) {
            impl->shutdown();
            error = "plugin host load request failed";
            return nullptr;
        }
        if (reply->type != ipc::FrameType::Response) {
            impl->shutdown();
            error = "plugin load rejected: " + reply->payload;
            return nullptr;
        }
        auto commands = parse_plugin_commands(reply->payload);
        if (!commands) {
            impl->shutdown();
            error = "invalid command list from plugin host";
            return nullptr;
        }
        impl->commands_ = std::move(*commands);
        return impl;
    }

    void start() {
        reader_ = std::thread([this] { read_loop(); });
    }

    // 关闭通道并等待宿主退出；幂等。
    void shutdown() {
        if (closed_.exchange(true)) {
            return;
        }
        alive_.store(false);
        transport_->close_write();
        if (!transport_->wait(2000)) {
            transport_->terminate();
            (void)transport_->wait(2000);
        }
        if (reader_.joinable()) {
            reader_.join();
        }
        transport_->close();
        fail_pending("plugin_host_closed");
    }

    bool send(ipc::FrameType type, std::uint32_t id, std::string_view method,
              std::string_view payload) {
        const auto bytes = detail::encode_frame(type, id, method, payload);
        if (bytes.size() < ipc::kHeaderSize) {
            return false;
        }
        std::lock_guard lock(write_mutex_);
        if (!alive_.load()) {
            return false;
        }
        return transport_->write_all(bytes);
    }

    std::optional<Reply> request(ipc::FrameType type, std::string_view method,
                                 std::string_view payload, int timeout_ms) {
        if (!alive_.load()) {
            return std::nullopt;
        }
        auto pending = std::make_shared<Pending>();
        const std::uint32_t id = next_id_.fetch_add(1);
        {
            std::lock_guard lock(mutex_);
            if (!alive_.load()) {
                return std::nullopt;
            }
            pending_[id] = pending;
        }
        if (!send(type, id, method, payload)) {
            std::lock_guard lock(mutex_);
            pending_.erase(id);
            return std::nullopt;
        }

        std::unique_lock lock(mutex_);
        if (timeout_ms <= 0) {
            cv_.wait(lock, [&] { return pending->done; });
        } else if (!cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                                 [&] { return pending->done; })) {
            // 超时后撤销请求记录并通知宿主取消，晚到的回包按未知 id 丢弃。
            pending_.erase(id);
            lock.unlock();
            (void)send(ipc::FrameType::Cancel, id, {}, {});
            return std::nullopt;
        }
        return Reply{pending->type, std::move(pending->method), std::move(pending->payload)};
    }

    Result<std::string> invoke(std::string_view name, std::string_view payload) {
        if (!alive_.load()) {
            return std::unexpected(Status::Failed);
        }
        const int wait_ms = command_timeout_ms_ > 0 ? command_timeout_ms_ + 1000 : 0;
        const auto reply = request(ipc::FrameType::Invoke, name, payload, wait_ms);
        if (!reply) {
            return std::unexpected(Status::Failed);
        }
        if (reply->type == ipc::FrameType::Response) {
            return reply->payload;
        }
        return std::unexpected(status_from_error_code(reply->payload));
    }

    void kill() { transport_->terminate(); }

    bool alive() const noexcept { return alive_.load(); }

    void read_loop() {
        std::array<std::byte, 64 * 1024> buffer{};
        for (;;) {
            const std::ptrdiff_t received = transport_->read(buffer);
            if (received <= 0) {
                handle_disconnect();
                return;
            }
            frame_reader_.append(
                std::span<const std::byte>(buffer.data(), static_cast<std::size_t>(received)));
            for (;;) {
                auto frame = frame_reader_.next();
                if (!frame) {
                    break;
                }
                dispatch(*frame);
            }
            if (frame_reader_.failed()) {
                handle_disconnect();
                return;
            }
        }
    }

    void dispatch(const detail::OwnedFrame& frame) {
        if (frame.type == ipc::FrameType::Hello) {
            if (frame.method != kPluginHostHelloMethod) {
                return;
            }
            const auto hello = parse_plugin_hello(frame.payload);
            std::lock_guard lock(mutex_);
            if (hello) {
                hello_ = *hello;
                hello_received_ = true;
            }
            cv_.notify_all();
            return;
        }
        if (frame.type != ipc::FrameType::Response && frame.type != ipc::FrameType::Error) {
            return;
        }
        std::lock_guard lock(mutex_);
        const auto it = pending_.find(frame.id);
        if (it == pending_.end()) {
            return;
        }
        const auto pending = it->second;
        pending->done = true;
        pending->type = frame.type;
        pending->method = frame.method;
        pending->payload = frame.payload;
        pending_.erase(it);
        cv_.notify_all();
    }

    void handle_disconnect() {
        bool expected = false;
        if (!disconnect_handled_.compare_exchange_strong(expected, true)) {
            return;
        }
        alive_.store(false);
        fail_pending("plugin_host_closed");
    }

    void fail_pending(std::string_view reason) {
        std::lock_guard lock(mutex_);
        for (auto& [id, pending] : pending_) {
            (void)id;
            pending->done = true;
            pending->type = ipc::FrameType::Error;
            pending->payload.assign(reason);
        }
        pending_.clear();
        cv_.notify_all();
    }

    std::unique_ptr<detail::HostTransport> transport_;
    std::thread reader_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::unordered_map<std::uint32_t, std::shared_ptr<Pending>> pending_;
    std::atomic<std::uint32_t> next_id_{1};
    std::atomic<bool> alive_{true};
    std::atomic<bool> closed_{false};
    std::atomic<bool> disconnect_handled_{false};
    bool hello_received_ = false;
    PluginHostHello hello_;
    std::mutex write_mutex_;
    detail::FrameReader frame_reader_;
    int command_timeout_ms_ = 30000;
    bool serial_ = false;
    std::vector<PluginCommandInfo> commands_;
};

// 跨崩溃的稳定句柄：代理命令持有它，重建时只替换 current。
struct PluginHostProcess::Handle {
    std::shared_ptr<Impl> acquire() {
        std::lock_guard lock(mutex);
        if (closed || degraded || !current) {
            return nullptr;
        }
        if (current->alive()) {
            return current;
        }
        if (restarts >= options.max_restarts) {
            degraded = true;
            return nullptr;
        }
        std::string error;
        auto fresh = Impl::connect(options, error);
        if (!fresh) {
            degraded = true;
            return nullptr;
        }
        ++restarts;
        ++total_restarts;
        current = std::move(fresh);
        return current;
    }

    void note_success() {
        std::lock_guard lock(mutex);
        restarts = 0;
    }

    void close() {
        std::shared_ptr<Impl> victim;
        {
            std::lock_guard lock(mutex);
            closed = true;
            victim = std::move(current);
        }
        if (victim) {
            victim->shutdown();
        }
    }

    mutable std::mutex mutex;
    std::shared_ptr<Impl> current;
    PluginHostOptions options;
    int restarts = 0;
    int total_restarts = 0;
    bool degraded = false;
    bool closed = false;
};

PluginHostProcess::PluginHostProcess(std::shared_ptr<Handle> handle) : handle_(std::move(handle)) {}

PluginHostProcess::~PluginHostProcess() {
    (void)detach();
    if (handle_) {
        handle_->close();
    }
}

std::unique_ptr<PluginHostProcess> PluginHostProcess::launch(const PluginHostOptions& options,
                                                             std::string& error) {
    auto impl = Impl::connect(options, error);
    if (!impl) {
        return nullptr;
    }
    auto handle = std::make_shared<Handle>();
    handle->options = options;
    handle->current = impl;

    std::unique_ptr<PluginHostProcess> host(new PluginHostProcess(std::move(handle)));
    host->commands_ = impl->commands_;
    host->path_ = options.plugin;
    return host;
}

bool PluginHostProcess::attach(CommandRegistry& commands, std::string& error) {
    if (!handle_) {
        error = "plugin host is not running";
        return false;
    }
    if (registry_ != nullptr) {
        error = "plugin host already attached";
        return false;
    }
    std::vector<std::string> added;
    for (const auto& command : commands_) {
        CommandDescriptor descriptor;
        descriptor.name = command.name;
        descriptor.capability = command.capability;
        descriptor.exec_on = ExecOn::Worker;
        descriptor.timeout_ms = handle_->options.attach.command_timeout_ms;
        descriptor.serial = handle_->options.attach.serial;
        auto handle = handle_;
        std::string name = command.name;
        descriptor.handler = [handle, name](std::string_view payload) -> Result<std::string> {
            auto impl = handle->acquire();
            if (!impl) {
                return std::unexpected(Status::Failed);
            }
            auto result = impl->invoke(name, payload);
            if (result.has_value()) {
                handle->note_success();
            }
            return result;
        };
        if (!commands.add(std::move(descriptor))) {
            for (const std::string& registered : added) {
                (void)commands.remove(registered);
            }
            error = "command already registered: " + command.name;
            return false;
        }
        added.push_back(command.name);
    }
    registered_names_ = std::move(added);
    registry_ = &commands;
    return true;
}

bool PluginHostProcess::detach() {
    if (registry_ == nullptr) {
        return false;
    }
    for (const std::string& name : registered_names_) {
        (void)registry_->remove(name);
    }
    registered_names_.clear();
    registry_ = nullptr;
    return true;
}

bool PluginHostProcess::alive() const noexcept {
    if (!handle_) {
        return false;
    }
    std::lock_guard lock(handle_->mutex);
    return handle_->current && handle_->current->alive();
}

bool PluginHostProcess::degraded() const noexcept {
    if (!handle_) {
        return true;
    }
    std::lock_guard lock(handle_->mutex);
    return handle_->degraded || handle_->closed;
}

int PluginHostProcess::restart_count() const noexcept {
    if (!handle_) {
        return 0;
    }
    std::lock_guard lock(handle_->mutex);
    return handle_->total_restarts;
}

void PluginHostProcess::kill() {
    if (!handle_) {
        return;
    }
    std::lock_guard lock(handle_->mutex);
    if (handle_->current) {
        handle_->current->kill();
    }
}

const std::vector<PluginCommandInfo>& PluginHostProcess::commands() const noexcept {
    return commands_;
}

const std::filesystem::path& PluginHostProcess::path() const noexcept { return path_; }

}  // namespace fns::kernel
