// http 命令集的 URL/编码纯函数（契约见 http_commands_url.h）。
#include "http_commands_url.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <utility>

#include "fns/kernel/log.h"
#include "fns/kernel/url_policy.h"

namespace fns::kernel::http_detail {

std::string lower_ascii(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() && lower_ascii(a) == lower_ascii(b);
}

namespace {

// 规范 origin：scheme://host[:port]，默认端口省略（https://h:443 ≡ https://h）。
std::string canonical_origin(const UrlParts& parts) {
    std::string origin = parts.scheme + "://" + parts.host;
    if (!parts.port.empty() && parts.port != (parts.scheme == "https" ? "443" : "80")) {
        origin += ":" + parts.port;
    }
    return origin;
}

// 路径段规范化：去掉 "." 段、按 ".." 回退（供相对 Location 拼接）。
std::string normalize_path(std::string_view path) {
    std::vector<std::string> segments;
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::string_view segment =
            path.substr(start, slash == std::string_view::npos ? std::string_view::npos
                                                               : slash - start);
        if (segment == "..") {
            if (!segments.empty()) {
                segments.pop_back();
            }
        } else if (!segment.empty() && segment != ".") {
            segments.emplace_back(segment);
        }
        if (slash == std::string_view::npos) {
            break;
        }
        start = slash + 1;
    }
    std::string out;
    for (const std::string& segment : segments) {
        out += "/" + segment;
    }
    return out.empty() ? std::string("/") : out;
}

}  // namespace

std::optional<std::string> origin_of(std::string_view url) {
    const auto parts = parse_url(url);
    if (!parts || (parts->scheme != "http" && parts->scheme != "https") || parts->host.empty()) {
        return std::nullopt;
    }
    return canonical_origin(*parts);
}

std::optional<std::pair<std::string, std::string>> split_url(std::string_view url) {
    const auto origin = origin_of(url);
    if (!origin) {
        return std::nullopt;
    }
    const std::size_t scheme_end = url.find("://");
    const std::size_t path_start = url.find('/', scheme_end + 3);
    const std::string rest = path_start == std::string_view::npos
                                 ? std::string("/")
                                 : std::string(url.substr(path_start));
    return std::make_pair(*origin, rest);
}

std::optional<std::string> resolve_location(std::string_view base_url, std::string_view location) {
    std::size_t begin = 0;
    std::size_t end = location.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(location[begin])) != 0) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(location[end - 1])) != 0) {
        --end;
    }
    const std::string_view loc = location.substr(begin, end - begin);
    if (loc.empty()) {
        return std::nullopt;
    }
    const std::size_t fragment = loc.find('#');
    const std::string_view usable = loc.substr(
        0, fragment == std::string_view::npos ? std::string_view::npos : fragment);
    if (usable.empty()) {
        return std::nullopt;  // 纯 fragment 跳转：fetch 语义下无意义，按非法处理。
    }
    const auto parts = parse_url(usable);
    if (parts) {
        return std::string(usable);  // 绝对 URL；scheme/白名单交给下一跳裁决。
    }
    auto base = split_url(base_url);
    if (!base) {
        return std::nullopt;
    }
    const std::string scheme = base->first.substr(0, base->first.find(':'));
    if (usable.starts_with("//")) {
        return scheme + ":" + std::string(usable);
    }
    std::string path_part = base->second;
    if (usable.starts_with("/")) {
        path_part = std::string(usable);
    } else {
        const std::size_t dir_end = path_part.find_last_of('/');
        path_part = (dir_end == std::string::npos ? std::string("/")
                                                  : path_part.substr(0, dir_end + 1)) +
                    std::string(usable);
    }
    // path 与 query 分开：段规范化只作用于 path。
    const std::size_t query = path_part.find('?');
    const std::string path = path_part.substr(0, query);
    const std::string tail = query == std::string::npos ? std::string() : path_part.substr(query);
    return base->first + normalize_path(path) + tail;
}

std::string find_header(const std::vector<HttpHeaderEntry>& headers, std::string_view name) {
    for (const HttpHeaderEntry& entry : headers) {
        if (iequals(entry.name, name)) {
            return entry.value;
        }
    }
    return std::string();
}

bool is_redirect_status(int status) {
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

bool is_valid_utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        if (lead < 0x80) {
            ++i;
            continue;
        }
        std::size_t extra = 0;
        unsigned char lo2 = 0x80;
        unsigned char hi2 = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF) {
            extra = 1;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            extra = 2;
            if (lead == 0xE0) {
                lo2 = 0xA0;
            }
            if (lead == 0xED) {
                hi2 = 0x9F;  // 代理区由 lead 界限排除。
            }
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            extra = 3;
            if (lead == 0xF0) {
                lo2 = 0x90;
            }
            if (lead == 0xF4) {
                hi2 = 0x8F;  // ≤ U+10FFFF 由 lead 上界保证。
            }
        } else {
            return false;
        }
        if (i + extra >= text.size()) {
            return false;
        }
        for (std::size_t k = 1; k <= extra; ++k) {
            const unsigned char cont = static_cast<unsigned char>(text[i + k]);
            const unsigned char lo = k == 1 ? lo2 : static_cast<unsigned char>(0x80);
            const unsigned char hi = k == 1 ? hi2 : static_cast<unsigned char>(0xBF);
            if (cont < lo || cont > hi) {
                return false;
            }
        }
        i += extra + 1;
    }
    return true;
}

std::string headers_to_json(const std::vector<HttpHeaderEntry>& headers) {
    struct Merged {
        std::string name;
        std::vector<std::string> values;
    };
    std::vector<Merged> merged;
    for (const HttpHeaderEntry& entry : headers) {
        bool hit = false;
        for (Merged& m : merged) {
            if (iequals(m.name, entry.name)) {
                m.values.push_back(entry.value);
                hit = true;
                break;
            }
        }
        if (!hit) {
            merged.push_back({entry.name, {entry.value}});
        }
    }
    std::string out = "{";
    for (std::size_t i = 0; i < merged.size(); ++i) {
        if (i != 0) {
            out += ",";
        }
        out += "\"" + json_escape(merged[i].name) + "\":";
        if (merged[i].values.size() == 1) {
            out += "\"" + json_escape(merged[i].values[0]) + "\"";
        } else {
            out += "[";
            for (std::size_t k = 0; k < merged[i].values.size(); ++k) {
                if (k != 0) {
                    out += ",";
                }
                out += "\"" + json_escape(merged[i].values[k]) + "\"";
            }
            out += "]";
        }
    }
    out += "}";
    return out;
}

}  // namespace fns::kernel::http_detail
