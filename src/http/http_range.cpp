#include "fns/kernel/http_range.h"

#include <cstddef>
#include <cstdint>

#include "fns/kernel/http_transport.h"

namespace fns::kernel {
namespace {

constexpr std::uint64_t kUint64Max = 0xFFFFFFFFFFFFFFFFull;

// 严格无符号十进制：长度非空、全数字、无前导零（"0" 除外）、不溢出。
bool parse_decimal(std::string_view text, std::uint64_t& out) {
    if (text.empty() || text.size() > 20) {
        return false;
    }
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    if (text.size() > 1 && text.front() == '0') {
        return false;
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (value > (kUint64Max - digit) / 10) {
            return false;  // 溢出即拒，不回绕。
        }
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

bool name_equals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const unsigned char ca = static_cast<unsigned char>(a[i]);
        const unsigned char cb = static_cast<unsigned char>(b[i]);
        const char la = (ca >= 'A' && ca <= 'Z') ? static_cast<char>(ca + 32) : a[i];
        const char lb = (cb >= 'A' && cb <= 'Z') ? static_cast<char>(cb + 32) : b[i];
        if (la != lb) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::optional<ContentRange> parse_content_range(std::string_view value) {
    // 单位必须是 "bytes"，后接恰好一个空格：不接受 "bytes="（那是请求头写法）。
    constexpr std::string_view kUnit = "bytes ";
    if (value.rfind(kUnit, 0) != 0) {
        return std::nullopt;
    }
    std::string_view rest = value.substr(kUnit.size());
    const std::size_t slash = rest.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view span_text = rest.substr(0, slash);
    const std::string_view total_text = rest.substr(slash + 1);

    ContentRange range;
    if (total_text == "*") {
        range.total_known = false;
    } else if (!parse_decimal(total_text, range.total)) {
        return std::nullopt;
    } else {
        range.total_known = true;
    }

    const std::size_t dash = span_text.find('-');
    if (dash == std::string_view::npos) {
        return std::nullopt;
    }
    if (!parse_decimal(span_text.substr(0, dash), range.start) ||
        !parse_decimal(span_text.substr(dash + 1), range.end)) {
        return std::nullopt;
    }
    if (range.start > range.end) {
        return std::nullopt;
    }
    if (range.total_known && (range.end >= range.total || range.start >= range.total)) {
        return std::nullopt;
    }
    if (!range.total_known && range.end == kUint64Max) {
        // 无 total 时 end 必须是真实末位下标，全 1 视为可疑编码。
        return std::nullopt;
    }
    return range;
}

const std::string* find_header(const std::vector<HttpHeaderEntry>& headers, std::string_view name) {
    for (const auto& entry : headers) {
        if (name_equals(entry.name, name)) {
            return &entry.value;
        }
    }
    return nullptr;
}

bool accepts_byte_ranges(const std::vector<HttpHeaderEntry>& headers) {
    const std::string* value = find_header(headers, "Accept-Ranges");
    if (value == nullptr) {
        return false;
    }
    // 值可以是逗号分隔的多令牌（如 "bytes, none"）：任一令牌等于 bytes 即算支持。
    std::size_t pos = 0;
    while (pos <= value->size()) {
        const std::size_t comma = value->find(',', pos);
        const std::size_t stop = (comma == std::string::npos) ? value->size() : comma;
        std::string_view token(value->data() + pos, stop - pos);
        while (!token.empty() && (token.front() == ' ' || token.front() == '\t')) {
            token.remove_prefix(1);
        }
        while (!token.empty() && (token.back() == ' ' || token.back() == '\t')) {
            token.remove_suffix(1);
        }
        if (name_equals(token, "bytes")) {
            return true;
        }
        if (comma == std::string::npos) {
            break;
        }
        pos = comma + 1;
    }
    return false;
}

}  // namespace fns::kernel
