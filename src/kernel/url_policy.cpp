#include "fns/kernel/url_policy.h"

#include <cstddef>

namespace fns::kernel {
namespace {

char lower_ascii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool equals_ignore_case(std::string_view left, std::string_view right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (lower_ascii(left[i]) != lower_ascii(right[i])) {
            return false;
        }
    }
    return true;
}

bool is_space(char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string_view trim_view(std::string_view text) noexcept {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool is_scheme_char(char c) noexcept {
    const char lower = lower_ascii(c);
    return (lower >= 'a' && lower <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '-' ||
           c == '.';
}

bool is_host_char(char c) noexcept {
    const char lower = lower_ascii(c);
    return (lower >= 'a' && lower <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
}

// 拆出 authority（去掉 path/query/fragment）。
std::string_view authority_of(std::string_view url, std::size_t separator) noexcept {
    std::string_view rest = url.substr(separator + 3);
    return rest.substr(0, rest.find_first_of("/?#"));
}

bool directive_has_token(std::string_view directive, std::string_view token) noexcept {
    std::size_t pos = 0;
    while (pos < directive.size()) {
        while (pos < directive.size() && is_space(directive[pos])) {
            ++pos;
        }
        const std::size_t begin = pos;
        while (pos < directive.size() && !is_space(directive[pos])) {
            ++pos;
        }
        if (pos > begin && equals_ignore_case(directive.substr(begin, pos - begin), token)) {
            return true;
        }
    }
    return false;
}

}  // namespace

std::optional<UrlParts> parse_url(std::string_view url) noexcept {
    const std::size_t separator = url.find("://");
    if (separator == std::string_view::npos || separator == 0) {
        return std::nullopt;
    }

    UrlParts parts;
    for (const char c : url.substr(0, separator)) {
        if (!is_scheme_char(c)) {
            return std::nullopt;
        }
        parts.scheme.push_back(lower_ascii(c));
    }

    std::string_view authority = authority_of(url, separator);
    // userinfo 不参与主机/端口判定。
    const std::size_t at = authority.rfind('@');
    if (at != std::string_view::npos) {
        authority = authority.substr(at + 1);
    }
    if (authority.empty()) {
        return std::nullopt;
    }

    std::string_view host = authority;
    if (authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        host = authority.substr(0, close + 1);
        const std::string_view tail = authority.substr(close + 1);
        if (!tail.empty()) {
            if (tail.front() != ':' || tail.size() == 1) {
                return std::nullopt;
            }
            parts.port.assign(tail.substr(1));
        }
    } else {
        const std::size_t colon = authority.rfind(':');
        if (colon != std::string_view::npos) {
            host = authority.substr(0, colon);
            if (host.find(':') != std::string_view::npos) {
                return std::nullopt;
            }
            parts.port.assign(authority.substr(colon + 1));
        }
    }
    if (host.empty()) {
        return std::nullopt;
    }

    parts.host.reserve(host.size());
    for (const char c : host) {
        parts.host.push_back(lower_ascii(c));
    }
    return parts;
}

bool is_loopback_host(std::string_view host) noexcept {
    return host == "127.0.0.1" || equals_ignore_case(host, "localhost") || host == "[::1]";
}

bool should_open_in_system_browser(std::string_view url) noexcept {
    if (url.empty()) {
        return false;
    }

    const std::size_t separator = url.find("://");
    if (separator == std::string_view::npos) {
        // 无 authority 的协议（mailto:/tel:）交给系统处理。
        const std::size_t colon = url.find(':');
        if (colon == std::string_view::npos) {
            return false;
        }
        const std::string_view scheme = url.substr(0, colon);
        return equals_ignore_case(scheme, "mailto") || equals_ignore_case(scheme, "tel");
    }

    const auto parts = parse_url(url);
    if (!parts) {
        return false;
    }
    if (parts->scheme != "http" && parts->scheme != "https") {
        return false;
    }
    return !is_loopback_host(parts->host);
}

std::optional<std::string> normalize_connect_origin(std::string_view origin) {
    const std::string_view text = trim_view(origin);
    const std::size_t separator = text.find("://");
    if (separator == std::string_view::npos || separator == 0) {
        return std::nullopt;
    }

    // CSP 源必须是精确 origin：拒绝凭据、路径、查询串、通配符与 IPv6。
    std::string_view full = text.substr(separator + 3);
    while (!full.empty() && full.back() == '/') {
        full.remove_suffix(1);
    }
    if (full.empty() || full.find_first_of("/?#*\\@") != std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view authority = authority_of(text, separator);

    const auto parts = parse_url(text);
    if (!parts || (parts->scheme != "http" && parts->scheme != "https")) {
        return std::nullopt;
    }
    if (parts->host.empty() || parts->host.front() == '[') {
        return std::nullopt;
    }
    if (!parts->port.empty()) {
        unsigned value = 0;
        for (const char c : parts->port) {
            if (c < '0' || c > '9') {
                return std::nullopt;
            }
            value = value * 10 + static_cast<unsigned>(c - '0');
            if (value > 65535) {
                return std::nullopt;
            }
        }
        if (value == 0) {
            return std::nullopt;
        }
    }
    for (const char c : parts->host) {
        if (!is_host_char(c)) {
            return std::nullopt;
        }
    }

    std::string result = parts->scheme + "://" + parts->host;
    if (!parts->port.empty()) {
        result += ":";
        result += parts->port;
    }
    return result;
}

std::string append_connect_origins(std::string_view policy,
                                   const std::vector<std::string>& origins) {
    if (policy.empty()) {
        return {};
    }

    std::vector<std::string> accepted;
    for (const std::string& origin : origins) {
        const auto normalized = normalize_connect_origin(origin);
        if (!normalized) {
            continue;
        }
        bool duplicate = false;
        for (const std::string& existing : accepted) {
            if (equals_ignore_case(existing, *normalized)) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            accepted.push_back(*normalized);
        }
    }
    if (accepted.empty()) {
        return std::string(policy);
    }

    std::vector<std::string> directives;
    bool has_connect_src = false;
    std::string_view rest = policy;
    while (true) {
        const std::size_t semicolon = rest.find(';');
        const std::string_view part = trim_view(rest.substr(0, semicolon));
        if (!part.empty()) {
            const std::size_t space = part.find_first_of(" \t\r\n");
            const std::string_view name = part.substr(0, space);
            if (equals_ignore_case(name, "connect-src")) {
                std::string directive(part);
                for (const std::string& origin : accepted) {
                    if (!directive_has_token(part, origin)) {
                        directive += " ";
                        directive += origin;
                    }
                }
                directives.push_back(std::move(directive));
                has_connect_src = true;
            } else {
                directives.emplace_back(part);
            }
        }
        if (semicolon == std::string_view::npos) {
            break;
        }
        rest.remove_prefix(semicolon + 1);
    }

    if (!has_connect_src) {
        std::string directive = "connect-src";
        for (const std::string& origin : accepted) {
            directive += " ";
            directive += origin;
        }
        directives.push_back(std::move(directive));
    }

    std::string out;
    for (std::size_t i = 0; i < directives.size(); ++i) {
        if (i != 0) {
            out += "; ";
        }
        out += directives[i];
    }
    return out;
}

}  // namespace fns::kernel
