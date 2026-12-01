#pragma once

#include <functional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace fns::kernel {

// 能力白名单：默认拒绝；显式 deny 优先于 allow 覆盖默认策略。
class CapabilityPolicy {
   public:
    CapabilityPolicy() = default;
    CapabilityPolicy(const CapabilityPolicy&) = delete;
    CapabilityPolicy& operator=(const CapabilityPolicy&) = delete;

    void allow(std::string_view capability);
    void deny(std::string_view capability);

    bool is_allowed(std::string_view capability) const;

    // 未显式列出的能力按此默认值判定，初始为 false（拒绝）。
    void set_default(bool allowed);

   private:
    std::set<std::string, std::less<>> allowed_;
    std::set<std::string, std::less<>> denied_;
    bool default_allowed_ = false;
    mutable std::shared_mutex mutex_;
};

}  // namespace fns::kernel
