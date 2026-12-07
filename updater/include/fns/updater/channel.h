#pragma once

#include <optional>
#include <string_view>

namespace fns::updater {

// 发布渠道。stable 订阅者只收 stable；beta 订阅者收两者——与 v1 同口径，
// 这是信任根之外的「发布面」判定，不参与验签。
enum class ReleaseChannel { Stable, Beta };

// 只接受 "stable"／"beta"（大小写敏感，与清单产出侧一致）。
std::optional<ReleaseChannel> parse_channel(std::string_view text) noexcept;

constexpr std::string_view channel_name(ReleaseChannel channel) noexcept {
    return channel == ReleaseChannel::Beta ? "beta" : "stable";
}

// subscribed 是否放行 published。
constexpr bool channel_accepts(ReleaseChannel subscribed, ReleaseChannel published) noexcept {
    return subscribed == ReleaseChannel::Beta || published == ReleaseChannel::Stable;
}

}  // namespace fns::updater
