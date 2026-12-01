#include "fns/kernel/security.h"

#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace fns::kernel {

void CapabilityPolicy::allow(std::string_view capability) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    allowed_.insert(std::string(capability));
    // allow 与 deny 互斥：显式允许时撤销同名的显式拒绝。
    denied_.erase(std::string(capability));
}

void CapabilityPolicy::deny(std::string_view capability) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    denied_.insert(std::string(capability));
    allowed_.erase(std::string(capability));
}

bool CapabilityPolicy::is_allowed(std::string_view capability) const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    if (denied_.contains(capability)) {
        return false;
    }
    if (allowed_.contains(capability)) {
        return true;
    }
    return default_allowed_;
}

void CapabilityPolicy::set_default(bool allowed) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    default_allowed_ = allowed;
}

}  // namespace fns::kernel
