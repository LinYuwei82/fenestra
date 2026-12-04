#include "fns/kernel/command.h"

#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/log.h"
#include "fns/kernel/platform.h"

namespace fns::kernel {
namespace {

// IPC 桥在 invoke 期间写入；Worker 线程由该次调用自行设置。嵌套命令不传
// source 时继承当前上下文，普通后端调用没有窗口上下文。
thread_local std::optional<std::size_t> tls_command_window_index;
// 命令上下文：CommandContextScope 安装，覆盖窗口来源并追加 runtime / cancel。
thread_local std::optional<CommandContext> tls_command_context;

}  // namespace

std::optional<std::size_t> current_command_window_index() { return tls_command_window_index; }

CommandContext current_command_context() {
    if (tls_command_context.has_value()) {
        return *tls_command_context;
    }
    return CommandContext{nullptr, tls_command_window_index, std::stop_token{}};
}

CommandContextScope::CommandContextScope(CommandContext context)
    : previous_(tls_command_context), previous_window_(tls_command_window_index) {
    // 窗口为空时继承外层上下文，与 CommandWindowScope 的 nullopt 语义一致。
    if (!context.window_index.has_value()) {
        context.window_index = tls_command_window_index;
    }
    tls_command_context = context;
    tls_command_window_index = context.window_index;
}

CommandContextScope::~CommandContextScope() {
    tls_command_context = previous_;
    tls_command_window_index = previous_window_;
}

CommandWindowScope::CommandWindowScope(std::optional<std::size_t> index)
    : previous_(tls_command_window_index) {
    // 独立 Worker 任务传 nullopt 时必须清除线程池中的旧来源，不能继承上一个
    // 任务；嵌套 invoke 的继承由 CommandRegistry::invoke 先解析当前上下文。
    tls_command_window_index = index;
}

CommandWindowScope::~CommandWindowScope() { tls_command_window_index = previous_; }

namespace {

// 处理器执行体：安装上下文并调用，异常统一转为 Failed 信封。直调与
// UI 线程 marshaling 两条路径共用，保证错误口径一致。
CommandResult run_handler(const CommandHandler& handler, std::string_view name,
                          std::string_view payload, Runtime* runtime,
                          std::optional<std::size_t> window_index, std::stop_token cancel) {
    try {
        CommandContextScope scope(CommandContext{runtime, window_index, cancel});
        return handler(payload);
    } catch (const std::exception& e) {
        return std::unexpected(CommandError{
            Status::Failed, "command \"" + std::string(name) + "\" handler threw: " + e.what()});
    } catch (...) {
        return std::unexpected(CommandError{
            Status::Failed,
            "command \"" + std::string(name) + "\" handler threw a non-standard exception"});
    }
}

}  // namespace

std::string make_error_envelope(std::string_view code, std::string_view detail) {
    std::string out = "{\"code\":\"" + std::string(code) + "\"";
    if (!detail.empty()) {
        out += ",\"detail\":\"" + json_escape(detail) + "\"";
    }
    out += "}";
    return out;
}

bool CommandRegistry::add(CommandDescriptor descriptor) {
    if (descriptor.name.empty() || !descriptor.handler) {
        return false;
    }

    std::unique_lock lock(mutex_);
    // emplace 在键已存在时不插入，天然拒绝重名且不覆盖原有处理器。
    const auto [it, inserted] = descriptors_.emplace(descriptor.name, std::move(descriptor));
    (void)it;
    return inserted;
}

const CommandDescriptor* CommandRegistry::find(std::string_view name) const {
    std::shared_lock lock(mutex_);
    const auto it = descriptors_.find(name);
    if (it == descriptors_.end()) {
        return nullptr;
    }
    // 有序列的节点地址稳定，释放锁后指针仍可读取。
    return &it->second;
}

bool CommandRegistry::remove(std::string_view name) {
    std::unique_lock lock(mutex_);
    const auto it = descriptors_.find(name);
    if (it == descriptors_.end()) {
        return false;
    }
    descriptors_.erase(it);
    return true;
}

CommandResult CommandRegistry::invoke(std::string_view name, std::string_view payload,
                                      std::optional<std::size_t> source_window,
                                      std::stop_token cancel) const {
    CommandHandler handler;
    Runtime* runtime = nullptr;
    Platform* platform = nullptr;
    ExecOn exec_on = ExecOn::Worker;
    {
        std::shared_lock lock(mutex_);
        const auto it = descriptors_.find(name);
        if (it == descriptors_.end()) {
            return std::unexpected(Status::NotFound);
        }
        // 复制处理器后在锁外执行，允许处理器内部再次访问注册表。
        handler = it->second.handler;
        runtime = runtime_;
        platform = platform_;
        exec_on = it->second.exec_on;
    }

    if (!handler) {
        return std::unexpected(Status::NotFound);
    }
    const auto effective_window =
        source_window.has_value() ? source_window : current_command_window_index();

    // Main 命令统一收口 UI 线程串行执行（狗粮 #18②）：非 UI 线程调用时经
    // post 转投并同步等结果，线程限定即 check-then-act 的原子性，处理器
    // 无需自带锁。UI 线程上直调（post-等待自身会死锁）；独立注册表（未挂
    // 平台）与无事件循环后端保持直调语义。
    if (exec_on == ExecOn::Main && platform != nullptr && !platform->running_on_ui_thread()) {
        std::promise<CommandResult> done;
        std::future<CommandResult> result = done.get_future();
        // name/payload 为调用方栈上视图：调用方在 future 上阻塞，生命周期覆盖任务执行。
        platform->post([&done, handler, name, payload, runtime, effective_window, cancel] {
            // 钉定调用方线程解析出的窗口来源：UI 线程此刻可能正处其他命令上下文，
            // 不能让 CommandContextScope 的 nullopt 继承规则串染到别的窗口。
            CommandWindowScope window_pin(effective_window);
            done.set_value(run_handler(handler, name, payload, runtime, effective_window, cancel));
        });
        return result.get();
    }
    return run_handler(handler, name, payload, runtime, effective_window, cancel);
}

void CommandRegistry::set_runtime(Runtime* runtime, Platform* platform) {
    std::unique_lock lock(mutex_);
    runtime_ = runtime;
    platform_ = platform;
}

Runtime* CommandRegistry::runtime() const {
    std::shared_lock lock(mutex_);
    return runtime_;
}

std::size_t CommandRegistry::size() const {
    std::shared_lock lock(mutex_);
    return descriptors_.size();
}

std::vector<CommandDescriptor> CommandRegistry::snapshot() const {
    std::shared_lock lock(mutex_);
    std::vector<CommandDescriptor> result;
    result.reserve(descriptors_.size());
    // std::map 已按名称升序，顺序遍历即为要求顺序。
    for (const auto& [name, descriptor] : descriptors_) {
        (void)name;
        result.push_back(descriptor);
    }
    return result;
}

}  // namespace fns::kernel
