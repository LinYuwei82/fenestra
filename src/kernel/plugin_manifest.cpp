#include "fns/kernel/plugin_manifest.h"

#include <charconv>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace fns::kernel {
namespace {

std::string_view trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

std::optional<std::uint32_t> parse_u32(std::string_view text) {
    std::uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<int> parse_version_component(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
    }
    int value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

PluginManifestError make_error(std::size_t line, std::string message) {
    return PluginManifestError{line, std::move(message)};
}

}  // namespace

std::string SemanticVersion::to_string() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

std::optional<SemanticVersion> parse_semantic_version(std::string_view text) {
    SemanticVersion version;
    int* fields[] = {&version.major, &version.minor, &version.patch};
    std::size_t field = 0;
    std::size_t begin = 0;
    while (field < 3) {
        const std::size_t dot = text.find('.', begin);
        if ((field < 2) != (dot != std::string_view::npos)) {
            return std::nullopt;
        }
        const std::string_view part =
            text.substr(begin, dot == std::string_view::npos ? std::string_view::npos : dot - begin);
        const auto parsed = parse_version_component(part);
        if (!parsed) {
            return std::nullopt;
        }
        *fields[field] = *parsed;
        ++field;
        if (dot == std::string_view::npos) {
            break;
        }
        begin = dot + 1;
    }
    return version;
}

int compare_semantic_version(const SemanticVersion& lhs, const SemanticVersion& rhs) {
    const int left[] = {lhs.major, lhs.minor, lhs.patch};
    const int right[] = {rhs.major, rhs.minor, rhs.patch};
    for (std::size_t i = 0; i < 3; ++i) {
        if (left[i] != right[i]) {
            return left[i] < right[i] ? -1 : 1;
        }
    }
    return 0;
}

std::string PluginManifestError::to_string() const {
    if (line == 0) {
        return message;
    }
    return "line " + std::to_string(line) + ": " + message;
}

std::filesystem::path plugin_manifest_path(const std::filesystem::path& plugin) {
    std::filesystem::path path = plugin;
    path += ".manifest";
    return path;
}

std::expected<PluginManifest, PluginManifestError> parse_plugin_manifest(std::string_view text) {
    PluginManifest manifest;
    bool seen_name = false;
    bool seen_version = false;
    bool seen_abi = false;
    bool seen_min_host = false;
    bool seen_max_host = false;
    std::size_t max_host_line = 0;

    std::size_t line_number = 0;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t end = text.find('\n', begin);
        const std::size_t length =
            end == std::string_view::npos ? text.size() - begin : end - begin;
        ++line_number;
        const std::string_view raw = text.substr(begin, length);
        begin = end == std::string_view::npos ? text.size() + 1 : end + 1;

        const std::string_view line = trim(raw);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            return std::unexpected(make_error(line_number, "缺少 '='"));
        }
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view value = trim(line.substr(eq + 1));
        if (key.empty() || value.empty()) {
            return std::unexpected(make_error(line_number, "键或值为空"));
        }

        if (key == "name") {
            if (seen_name) {
                return std::unexpected(make_error(line_number, "重复键 name"));
            }
            manifest.name = std::string(value);
            seen_name = true;
        } else if (key == "version") {
            if (seen_version) {
                return std::unexpected(make_error(line_number, "重复键 version"));
            }
            const auto parsed = parse_semantic_version(value);
            if (!parsed) {
                return std::unexpected(
                    make_error(line_number, "version 不是合法的语义化版本（应为 major.minor.patch）"));
            }
            manifest.version = *parsed;
            seen_version = true;
        } else if (key == "abi") {
            if (seen_abi) {
                return std::unexpected(make_error(line_number, "重复键 abi"));
            }
            const auto parsed = parse_u32(value);
            if (!parsed) {
                return std::unexpected(make_error(line_number, "abi 必须是非负整数"));
            }
            manifest.abi = *parsed;
            seen_abi = true;
        } else if (key == "min_host") {
            if (seen_min_host) {
                return std::unexpected(make_error(line_number, "重复键 min_host"));
            }
            const auto parsed = parse_semantic_version(value);
            if (!parsed) {
                return std::unexpected(make_error(line_number, "min_host 不是合法的语义化版本"));
            }
            manifest.min_host = *parsed;
            seen_min_host = true;
        } else if (key == "max_host") {
            if (seen_max_host) {
                return std::unexpected(make_error(line_number, "重复键 max_host"));
            }
            const auto parsed = parse_semantic_version(value);
            if (!parsed) {
                return std::unexpected(make_error(line_number, "max_host 不是合法的语义化版本"));
            }
            manifest.max_host = *parsed;
            seen_max_host = true;
            max_host_line = line_number;
        } else {
            return std::unexpected(make_error(line_number, "未知键 " + std::string(key)));
        }
    }

    if (!seen_name) {
        return std::unexpected(make_error(0, "缺少必填键 name"));
    }
    if (!seen_version) {
        return std::unexpected(make_error(0, "缺少必填键 version"));
    }
    if (!seen_abi) {
        return std::unexpected(make_error(0, "缺少必填键 abi"));
    }
    if (manifest.min_host && manifest.max_host &&
        compare_semantic_version(*manifest.min_host, *manifest.max_host) > 0) {
        return std::unexpected(make_error(max_host_line, "min_host 不能大于 max_host"));
    }
    return manifest;
}

std::expected<PluginManifest, PluginManifestError> load_plugin_manifest(
    const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::unexpected(make_error(0, "无法读取插件清单: " + path.string()));
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parse_plugin_manifest(text);
}

PluginCompatibility check_plugin_compatibility(const PluginManifest& manifest,
                                               std::uint32_t host_abi,
                                               const SemanticVersion& host_version) {
    if (manifest.abi != host_abi) {
        return {false, "插件 ABI " + std::to_string(manifest.abi) + " 与宿主 ABI " +
                           std::to_string(host_abi) + " 不一致"};
    }
    if (manifest.min_host &&
        compare_semantic_version(host_version, *manifest.min_host) < 0) {
        return {false, "宿主版本 " + host_version.to_string() + " 低于插件要求的最低版本 " +
                           manifest.min_host->to_string()};
    }
    if (manifest.max_host &&
        compare_semantic_version(host_version, *manifest.max_host) > 0) {
        return {false, "宿主版本 " + host_version.to_string() + " 高于插件声明的最高版本 " +
                           manifest.max_host->to_string()};
    }
    return {true, {}};
}

}  // namespace fns::kernel
