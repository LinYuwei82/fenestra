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
    std::string out = std::to_string(request.command_timeout_ms);
    out.push_back('\0');
    out.push_back(request.serial ? '1' : '0');
    out.push_back('\0');
    const std::u8string utf8 = request.plugin.u8string();
    out.append(reinterpret_cast<const char*>(utf8.data()), utf8.size());
    return out;
}

std::optional<PluginHostLoadRequest> parse_plugin_load(std::string_view payload) {
    const std::size_t first = payload.find('\0');
    if (first == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t second = payload.find('\0', first + 1);
    if (second == std::string_view::npos || second != first + 2) {
        return std::nullopt;
    }
    const auto timeout = parse_int(payload.substr(0, first));
    if (!timeout) {
        return std::nullopt;
    }
    const char serial = payload[first + 1];
    if (serial != '0' && serial != '1') {
        return std::nullopt;
    }
    PluginHostLoadRequest request;
    request.command_timeout_ms = *timeout;
    request.serial = serial == '1';
    const std::string_view path = payload.substr(second + 1);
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

}  // namespace fns::kernel
