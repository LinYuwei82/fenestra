#include "fns/kernel/command.h"

#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/log.h"

namespace fns::kernel {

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

CommandResult CommandRegistry::invoke(std::string_view name, std::string_view payload) const {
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
