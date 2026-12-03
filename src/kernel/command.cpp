#include "fns/kernel/command.h"

#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/log.h"

namespace fns::kernel {
namespace {

// IPC 桥在 invoke 期间写入；Worker 线程由该次调用自行设置。嵌套命令不传
// source 时继承当前上下文，普通后端调用没有窗口上下文。
thread_local std::optional<std::size_t> tls_command_window_index;

}  // namespace

std::optional<std::size_t> current_command_window_index() {
    return tls_command_window_index;
}

CommandWindowScope::CommandWindowScope(std::optional<std::size_t> index)
    : previous_(tls_command_window_index) {
    // 独立 Worker 任务传 nullopt 时必须清除线程池中的旧来源，不能继承上一个
    // 任务；嵌套 invoke 的继承由 CommandRegistry::invoke 先解析当前上下文。
    tls_command_window_index = index;
}

CommandWindowScope::~CommandWindowScope() { tls_command_window_index = previous_; }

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
                                       std::optional<std::size_t> source_window) const {
    CommandHandler handler;
    {
        std::shared_lock lock(mutex_);
        const auto it = descriptors_.find(name);
        if (it == descriptors_.end()) {
            return std::unexpected(Status::NotFound);
        }
        // 复制处理器后在锁外执行，允许处理器内部再次访问注册表。
        handler = it->second.handler;
    }

    if (!handler) {
        return std::unexpected(Status::NotFound);
    }
    try {
        const auto effective_window =
            source_window.has_value() ? source_window : current_command_window_index();
        CommandWindowScope scope(effective_window);
        return handler(payload);
    } catch (...) {
        return std::unexpected(Status::Failed);
    }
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
