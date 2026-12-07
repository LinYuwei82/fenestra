#include "fns/updater/version.h"

#include <charconv>
#include <system_error>

namespace fns::updater {
namespace {

// 一段必须是非空纯十进制数字，且不超过 uint32。
bool parse_component(std::string_view text, std::uint32_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    std::uint64_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size() || value > 0xFFFF'FFFFull) {
        return false;
    }
    out = static_cast<std::uint32_t>(value);
    return true;
}

}  // namespace

std::optional<Version> parse_version(std::string_view text) noexcept {
    std::uint32_t parts[3] = {0, 0, 0};
    std::size_t index = 0;
    std::size_t cursor = 0;
    while (true) {
        if (index == 3) {
            return std::nullopt;  // 段数超过 3
        }
        const auto dot = text.find('.', cursor);
        if (!parse_component(text.substr(cursor, dot - cursor), parts[index])) {
            return std::nullopt;
        }
        ++index;
        if (dot == std::string_view::npos) {
            break;
        }
        cursor = dot + 1;
    }
    if (index != 3) {
        return std::nullopt;  // 段数不足 3
    }
    return Version{parts[0], parts[1], parts[2]};
}

std::string format_version(const Version& version) {
    return std::to_string(version.major) + "." + std::to_string(version.minor) + "." +
           std::to_string(version.patch);
}

}  // namespace fns::updater
