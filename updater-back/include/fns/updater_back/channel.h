#pragma once

#include <string_view>

namespace fns::updater_back {

// 发布渠道：stable 为默认正式渠道，beta 用于灰度与提前验证。
// 比较顺序即放行范围（beta 同时接收 stable 发布）。
enum class ReleaseChannel {
    Stable = 0,
    Beta = 1,
};

// 解析 "stable" / "beta"（大小写不敏感）；失败返回 false 并保持 out 不变。
bool parse_channel(std::string_view text, ReleaseChannel& out) noexcept;

// 规范化名称，用于日志、状态与清单输出。
constexpr std::string_view channel_name(ReleaseChannel channel) noexcept {
    return channel == ReleaseChannel::Beta ? "beta" : "stable";
}

// 渠道可见性：stable 只接收 stable 发布，beta 同时接收 beta 与 stable 发布。
constexpr bool channel_accepts(ReleaseChannel configured, ReleaseChannel published) noexcept {
    if (configured == ReleaseChannel::Beta) {
        return true;
    }
    return published == ReleaseChannel::Stable;
}

}  // namespace fns::updater_back
