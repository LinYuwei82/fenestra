#include "fns/updater_back/version.h"

#include <charconv>
#include <system_error>

namespace fns::updater_back {
namespace {

// 解析一段非空十进制数字，遇到非数字或溢出即失败。
bool parse_component(std::string_view text, std::uint32_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    std::uint64_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return false;
    }
    if (value > 0xFFFF'FFFFull) {
        return false;
    }
    out = static_cast<std::uint32_t>(value);
    return true;
}

}  // namespace

std::expected<Version, UpdateError> parse_version(std::string_view text) noexcept {
    const auto first = text.find('.');
    if (first == std::string_view::npos) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    const auto second = text.find('.', first + 1);
    if (second == std::string_view::npos) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    if (text.find('.', second + 1) != std::string_view::npos) {
        return std::unexpected(UpdateError::InvalidManifest);
    }

    Version version;
    if (!parse_component(text.substr(0, first), version.major) ||
        !parse_component(text.substr(first + 1, second - first - 1), version.minor) ||
        !parse_component(text.substr(second + 1), version.patch)) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    return version;
}

std::string format(const Version& version) {
    return std::to_string(version.major) + "." + std::to_string(version.minor) + "." +
           std::to_string(version.patch);
}

}  // namespace fns::updater_back
