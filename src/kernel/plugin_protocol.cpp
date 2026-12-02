#include "fns/kernel/plugin_protocol.h"

#include <charconv>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fns::kernel {
namespace {

std::string_view trim_newline(std::string_view line) {
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
        line.remove_suffix(1);
    }
    return line;
}

std::optional<std::uint32_t> parse_u32(std::string_view text) {
    std::uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<int> parse_int(std::string_view text) {
    int value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

}  // namespace

std::string encode_plugin_hello(const PluginHostHello& hello) {
    return "protocol=" + std::to_string(hello.protocol) + "\nabi=" + std::to_string(hello.abi) +
           "\npid=" + std::to_string(hello.pid) + "\n";
}

std::optional<PluginHostHello> parse_plugin_hello(std::string_view payload) {
    PluginHostHello hello;
    bool seen_protocol = false;
    bool seen_abi = false;
    bool seen_pid = false;
    std::size_t begin = 0;
    while (begin < payload.size()) {
        const std::size_t end = payload.find('\n', begin);
        const std::string_view line = trim_newline(payload.substr(
            begin, end == std::string_view::npos ? std::string_view::npos : end - begin));
        begin = end == std::string_view::npos ? payload.size() : end + 1;
        if (line.empty()) {
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view key = line.substr(0, eq);
        const std::string_view value = line.substr(eq + 1);
        if (key == "protocol") {
            const auto parsed = parse_u32(value);
            if (!parsed) {
                return std::nullopt;
            }
            hello.protocol = *parsed;
            seen_protocol = true;
        } else if (key == "abi") {
            const auto parsed = parse_u32(value);
            if (!parsed) {
                return std::nullopt;
            }
            hello.abi = *parsed;
            seen_abi = true;
        } else if (key == "pid") {
            const auto parsed = parse_u32(value);
            if (!parsed) {
                return std::nullopt;
            }
            hello.pid = *parsed;
            seen_pid = true;
        }
    }
    if (!seen_protocol || !seen_abi || !seen_pid) {
        return std::nullopt;
    }
    return hello;
}

std::string encode_plugin_load(const PluginHostLoadRequest& request) {
    std::string out = "v3";
    out.push_back('\0');
    out += std::to_string(request.command_timeout_ms);
    out.push_back('\0');
    out.push_back(request.serial ? '1' : '0');
    out.push_back('\0');
    out.push_back(request.signature_policy == PluginSignaturePolicy::Require ? '1' : '0');
    out.push_back('\0');
    out += request.public_key;
    out.push_back('\0');
    const std::u8string utf8 = request.plugin.u8string();
    out.append(reinterpret_cast<const char*>(utf8.data()), utf8.size());
    return out;
}

std::optional<PluginHostLoadRequest> parse_plugin_load(std::string_view payload) {
    constexpr std::string_view prefix = "v3";
    if (!payload.starts_with(prefix) || payload.size() < prefix.size() + 1 ||
        payload[prefix.size()] != '\0') {
        return std::nullopt;
    }

    std::size_t cursor = prefix.size() + 1;
    auto take_field = [&](std::string_view& out) {
        const std::size_t end = payload.find('\0', cursor);
        if (end == std::string_view::npos) {
            return false;
        }
        out = payload.substr(cursor, end - cursor);
        cursor = end + 1;
        return true;
    };

    std::string_view timeout_text;
    std::string_view serial_text;
    std::string_view policy_text;
    std::string_view public_key;
    if (!take_field(timeout_text) || !take_field(serial_text) || !take_field(policy_text) ||
        !take_field(public_key)) {
        return std::nullopt;
    }
    const auto timeout = parse_int(timeout_text);
    if (!timeout) {
        return std::nullopt;
    }
    if (serial_text != "0" && serial_text != "1") {
        return std::nullopt;
    }
    if (policy_text != "0" && policy_text != "1") {
        return std::nullopt;
    }

    PluginHostLoadRequest request;
    request.command_timeout_ms = *timeout;
    request.serial = serial_text == "1";
    request.signature_policy =
        policy_text == "1" ? PluginSignaturePolicy::Require : PluginSignaturePolicy::AllowUnsigned;
    request.public_key = std::string(public_key);
    const std::string_view path = payload.substr(cursor);
    const std::u8string utf8(reinterpret_cast<const char8_t*>(path.data()), path.size());
    request.plugin = std::filesystem::path(utf8);
    return request;
}

std::string encode_plugin_commands(const std::vector<PluginCommandInfo>& commands) {
    std::string out;
    for (const auto& command : commands) {
        out += command.name;
        out.push_back('\t');
        out += command.capability;
        out.push_back('\n');
    }
    return out;
}

std::optional<std::vector<PluginCommandInfo>> parse_plugin_commands(std::string_view payload) {
    std::vector<PluginCommandInfo> commands;
    std::size_t begin = 0;
    while (begin < payload.size()) {
        const std::size_t end = payload.find('\n', begin);
        const std::string_view line = trim_newline(payload.substr(
            begin, end == std::string_view::npos ? std::string_view::npos : end - begin));
        begin = end == std::string_view::npos ? payload.size() : end + 1;
        if (line.empty()) {
            continue;
        }
        const std::size_t tab = line.find('\t');
        if (tab == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view name = line.substr(0, tab);
        const std::string_view capability = line.substr(tab + 1);
        if (name.empty() || capability.empty()) {
            return std::nullopt;
        }
        commands.push_back({std::string(name), std::string(capability)});
    }
    return commands;
}

std::string encode_plugin_load_result(const PluginHostLoadResult& result) {
    std::string out = "v3";
    out.push_back('\0');
    out += result.name;
    out.push_back('\0');
    out += result.version;
    out.push_back('\0');
    out += std::to_string(result.abi);
    out.push_back('\0');
    out += encode_plugin_commands(result.commands);
    return out;
}

std::optional<PluginHostLoadResult> parse_plugin_load_result(std::string_view payload) {
    constexpr std::string_view prefix = "v3";
    if (!payload.starts_with(prefix) || payload.size() < prefix.size() + 1 ||
        payload[prefix.size()] != '\0') {
        return std::nullopt;
    }
    std::size_t cursor = prefix.size() + 1;
    auto take_field = [&](std::string_view& out) {
        const std::size_t end = payload.find('\0', cursor);
        if (end == std::string_view::npos) {
            return false;
        }
        out = payload.substr(cursor, end - cursor);
        cursor = end + 1;
        return true;
    };

    std::string_view name;
    std::string_view version;
    std::string_view abi_text;
    if (!take_field(name) || !take_field(version) || !take_field(abi_text) || name.empty()) {
        return std::nullopt;
    }
    const auto abi = parse_u32(abi_text);
    if (!abi) {
        return std::nullopt;
    }
    auto commands = parse_plugin_commands(payload.substr(cursor));
    if (!commands) {
        return std::nullopt;
    }
    PluginHostLoadResult result;
    result.name = std::string(name);
    result.version = std::string(version);
    result.abi = *abi;
    result.commands = std::move(*commands);
    return result;
}

std::string encode_plugin_install(const PluginHostInstallRequest& request) {
    std::string out = "v3i";
    auto append = [&](std::string_view field) {
        out.push_back('\0');
        out.append(field);
    };
    append(std::to_string(request.load.command_timeout_ms));
    append(request.load.serial ? "1" : "0");
    append(request.load.signature_policy == PluginSignaturePolicy::Require ? "1" : "0");
    append(request.load.public_key);
    const std::u8string target = request.load.plugin.u8string();
    append(std::string_view(reinterpret_cast<const char*>(target.data()), target.size()));
    const std::u8string source = request.source.u8string();
    append(std::string_view(reinterpret_cast<const char*>(source.data()), source.size()));
    return out;
}

std::optional<PluginHostInstallRequest> parse_plugin_install(std::string_view payload) {
    constexpr std::string_view prefix = "v3i";
    if (!payload.starts_with(prefix) || payload.size() < prefix.size() + 1 ||
        payload[prefix.size()] != '\0') {
        return std::nullopt;
    }
    std::size_t cursor = prefix.size() + 1;
    auto take_field = [&](std::string_view& out) {
        const std::size_t end = payload.find('\0', cursor);
        if (end == std::string_view::npos) {
            return false;
        }
        out = payload.substr(cursor, end - cursor);
        cursor = end + 1;
        return true;
    };

    std::string_view timeout_text;
    std::string_view serial_text;
    std::string_view policy_text;
    std::string_view public_key;
    std::string_view target;
    if (!take_field(timeout_text) || !take_field(serial_text) || !take_field(policy_text) ||
        !take_field(public_key) || !take_field(target)) {
        return std::nullopt;
    }
    const std::string_view source = payload.substr(cursor);
    const auto timeout = parse_int(timeout_text);
    if (!timeout || (serial_text != "0" && serial_text != "1") ||
        (policy_text != "0" && policy_text != "1") || target.empty() || source.empty()) {
        return std::nullopt;
    }
    PluginHostInstallRequest request;
    request.load.command_timeout_ms = *timeout;
    request.load.serial = serial_text == "1";
    request.load.signature_policy =
        policy_text == "1" ? PluginSignaturePolicy::Require : PluginSignaturePolicy::AllowUnsigned;
    request.load.public_key = std::string(public_key);
    const std::u8string target_utf8(reinterpret_cast<const char8_t*>(target.data()), target.size());
    request.load.plugin = std::filesystem::path(target_utf8);
    const std::u8string source_utf8(reinterpret_cast<const char8_t*>(source.data()), source.size());
    request.source = std::filesystem::path(source_utf8);
    return request;
}

}  // namespace fns::kernel
