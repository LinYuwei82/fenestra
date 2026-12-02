#include "fns/kernel/clipboard.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace fns::kernel {
namespace {

std::string offset_digits(std::size_t value) {
    std::string digits(10, '0');
    for (int index = 9; index >= 0 && value != 0; --index) {
        digits[static_cast<std::size_t>(index)] = static_cast<char>('0' + value % 10);
        value /= 10;
    }
    return digits;
}

// 头部固定为 10 位十进制偏移，替换时长度不变，因此偏移计算可以先做。
void replace_offset(std::string& header, std::string_view key, std::size_t value) {
    const std::size_t position = header.find(key);
    if (position == std::string::npos) {
        return;
    }
    header.replace(position + key.size(), 10, offset_digits(value));
}

std::optional<std::size_t> read_offset(std::string_view data, std::string_view key) {
    const std::size_t position = data.find(key);
    if (position == std::string_view::npos || position + key.size() + 10 > data.size()) {
        return std::nullopt;
    }
    std::size_t value = 0;
    const std::size_t begin = position + key.size();
    for (std::size_t index = 0; index < 10; ++index) {
        const char digit = data[begin + index];
        if (digit < '0' || digit > '9') {
            return std::nullopt;
        }
        value = value * 10 + static_cast<std::size_t>(digit - '0');
    }
    return value;
}

}  // namespace

std::string make_cf_html(std::string_view html, std::string_view source_url) {
    std::string header =
        "Version:0.9\r\n"
        "StartHTML:0000000000\r\n"
        "EndHTML:0000000000\r\n"
        "StartFragment:0000000000\r\n"
        "EndFragment:0000000000\r\n";
    if (!source_url.empty()) {
        header += "SourceURL:";
        header += source_url;
        header += "\r\n";
    }

    static constexpr std::string_view kPrefix = "<html><body>\r\n<!--StartFragment-->";
    static constexpr std::string_view kSuffix = "<!--EndFragment-->\r\n</body></html>";

    const std::size_t start_html = header.size();
    const std::size_t start_fragment = start_html + kPrefix.size();
    const std::size_t end_fragment = start_fragment + html.size();
    const std::size_t end_html = end_fragment + kSuffix.size();

    replace_offset(header, "StartHTML:", start_html);
    replace_offset(header, "EndHTML:", end_html);
    replace_offset(header, "StartFragment:", start_fragment);
    replace_offset(header, "EndFragment:", end_fragment);

    std::string payload;
    payload.reserve(end_html);
    payload += header;
    payload += kPrefix;
    payload.append(html);
    payload += kSuffix;
    return payload;
}

std::optional<std::string> parse_cf_html(std::string_view data) noexcept {
    const auto start = read_offset(data, "StartFragment:");
    const auto end = read_offset(data, "EndFragment:");
    if (start.has_value() && end.has_value() && *end >= *start && *end <= data.size()) {
        return std::string(data.substr(*start, *end - *start));
    }

    static constexpr std::string_view kStartMarker = "<!--StartFragment-->";
    static constexpr std::string_view kEndMarker = "<!--EndFragment-->";
    const std::size_t begin = data.find(kStartMarker);
    const std::size_t finish = data.find(kEndMarker);
    if (begin == std::string_view::npos || finish == std::string_view::npos ||
        finish < begin + kStartMarker.size()) {
        return std::nullopt;
    }
    return std::string(
        data.substr(begin + kStartMarker.size(), finish - begin - kStartMarker.size()));
}

}  // namespace fns::kernel
