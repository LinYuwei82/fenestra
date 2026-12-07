#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace fns::updater {

// 三段十进制版本，与发布链产出的清单 version 字段同形（"1.4.1"）。
// 不接受 "v" 前缀、段数不等于 3、空段或溢出 uint32 的输入；预发布标记不属于本类型。
struct Version {
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t patch = 0;

    friend constexpr std::strong_ordering operator<=>(const Version& lhs,
                                                     const Version& rhs) noexcept {
        if (auto cmp = lhs.major <=> rhs.major; cmp != 0) {
            return cmp;
        }
        if (auto cmp = lhs.minor <=> rhs.minor; cmp != 0) {
            return cmp;
        }
        return lhs.patch <=> rhs.patch;
    }

    friend constexpr bool operator==(const Version& lhs, const Version& rhs) noexcept = default;
};

// 解析失败返回 nullopt（清单解析层把它换算成 InvalidManifest）。
std::optional<Version> parse_version(std::string_view text) noexcept;

std::string format_version(const Version& version);

}  // namespace fns::updater
