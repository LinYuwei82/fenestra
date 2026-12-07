#pragma once

#include <compare>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "fns/updater_back/error.h"

namespace fns::updater_back {

// 语义化版本（major.minor.patch）；比较顺序即发布先后。
struct Version {
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t patch = 0;

    auto operator<=>(const Version&) const = default;
};

// 解析 "1.4.2" 形式；格式非法或数字溢出时返回 InvalidManifest。
std::expected<Version, UpdateError> parse_version(std::string_view text) noexcept;

std::string format(const Version& version);

}  // namespace fns::updater_back
