#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// 命令运行时内部使用的极简 JSON 扫描器：只做语法校验与字段提取，不构造 DOM。
namespace fns::detail {

inline bool is_space(char c) noexcept { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

inline void skip_ws(std::string_view text, std::size_t& pos) noexcept {
    while (pos < text.size() && is_space(text[pos])) {
        ++pos;
    }
}

inline int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

// 按 UTF-8 追加一个码点，供 \uXXXX（含代理对）解码使用。
inline void append_utf8(std::string& out, std::uint32_t code_point) {
    if (code_point <= 0x7F) {
        out.push_back(static_cast<char>(code_point));
    } else if (code_point <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else if (code_point <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
}

inline bool parse_hex4(std::string_view text, std::size_t& pos, std::uint32_t& value) {
    if (pos + 4 > text.size()) {
        return false;
    }
    value = 0;
    for (int i = 0; i < 4; ++i) {
        const int digit = hex_digit(text[pos]);
        if (digit < 0) {
            return false;
        }
        value = (value << 4) | static_cast<std::uint32_t>(digit);
        ++pos;
    }
    return true;
}

// 解码 JSON 字符串字面量（pos 指向起始引号），输出 UTF-8 文本。
inline bool parse_string(std::string_view text, std::size_t& pos, std::string& out) {
    if (pos >= text.size() || text[pos] != '"') {
        return false;
    }
    ++pos;
    out.clear();

    while (pos < text.size()) {
        const char c = text[pos++];
        if (c == '"') {
            return true;
        }
        if (c != '\\') {
            if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
            out.push_back(c);
            continue;
        }

        if (pos >= text.size()) {
            return false;
        }
        const char escape = text[pos++];
        switch (escape) {
            case '"':
                out.push_back('"');
                break;
            case '\\':
                out.push_back('\\');
                break;
            case '/':
                out.push_back('/');
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                std::uint32_t code_point = 0;
                if (!parse_hex4(text, pos, code_point)) {
                    return false;
                }
                // 高位代理必须紧跟低位代理，合并为一个码点。
                if (code_point >= 0xD800 && code_point <= 0xDBFF) {
                    if (pos + 2 > text.size() || text[pos] != '\\' || text[pos + 1] != 'u') {
                        return false;
                    }
                    pos += 2;
                    std::uint32_t low = 0;
                    if (!parse_hex4(text, pos, low) || low < 0xDC00 || low > 0xDFFF) {
                        return false;
                    }
                    code_point = 0x10000 + ((code_point - 0xD800) << 10) + (low - 0xDC00);
                } else if (code_point >= 0xDC00 && code_point <= 0xDFFF) {
                    return false;
                }
                append_utf8(out, code_point);
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

// 严格校验 JSON 数字语法，避免 "1-2" 这类非法文本被当成合法值。
inline bool skip_number(std::string_view text, std::size_t& pos) {
    if (pos < text.size() && text[pos] == '-') {
        ++pos;
    }
    if (pos >= text.size()) {
        return false;
    }
    if (text[pos] == '0') {
        ++pos;
    } else if (text[pos] >= '1' && text[pos] <= '9') {
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            ++pos;
        }
    } else {
        return false;
    }

    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        const std::size_t digits = pos;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            ++pos;
        }
        if (pos == digits) {
            return false;
        }
    }

    if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
        ++pos;
        if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) {
            ++pos;
        }
        const std::size_t digits = pos;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            ++pos;
        }
        if (pos == digits) {
            return false;
        }
    }
    return true;
}

inline bool skip_value(std::string_view text, std::size_t& pos);

inline bool skip_object(std::string_view text, std::size_t& pos) {
    ++pos;  // 跳过 '{'
    skip_ws(text, pos);
    if (pos < text.size() && text[pos] == '}') {
        ++pos;
        return true;
    }
    while (pos < text.size()) {
        std::string key;
        if (!parse_string(text, pos, key)) {
            return false;
        }
        skip_ws(text, pos);
        if (pos >= text.size() || text[pos] != ':') {
            return false;
        }
        ++pos;
        if (!skip_value(text, pos)) {
            return false;
        }
        skip_ws(text, pos);
        if (pos >= text.size()) {
            return false;
        }
        const char separator = text[pos++];
        if (separator == '}') {
            return true;
        }
        if (separator != ',') {
            return false;
        }
        skip_ws(text, pos);
    }
    return false;
}

inline bool skip_array(std::string_view text, std::size_t& pos) {
    ++pos;  // 跳过 '['
    skip_ws(text, pos);
    if (pos < text.size() && text[pos] == ']') {
        ++pos;
        return true;
    }
    while (pos < text.size()) {
        if (!skip_value(text, pos)) {
            return false;
        }
        skip_ws(text, pos);
        if (pos >= text.size()) {
            return false;
        }
        const char separator = text[pos++];
        if (separator == ']') {
            return true;
        }
        if (separator != ',') {
            return false;
        }
    }
    return false;
}

inline bool skip_value(std::string_view text, std::size_t& pos) {
    skip_ws(text, pos);
    if (pos >= text.size()) {
        return false;
    }
    const char c = text[pos];
    if (c == '"') {
        std::string ignored;
        return parse_string(text, pos, ignored);
    }
    if (c == '{') {
        return skip_object(text, pos);
    }
    if (c == '[') {
        return skip_array(text, pos);
    }
    if (text.compare(pos, 4, "true") == 0) {
        pos += 4;
        return true;
    }
    if (text.compare(pos, 5, "false") == 0) {
        pos += 5;
        return true;
    }
    if (text.compare(pos, 4, "null") == 0) {
        pos += 4;
        return true;
    }
    return skip_number(text, pos);
}

// 只扫描顶层对象的成员，嵌套值整体跳过，避免同名字段被误读。
inline bool find_member(std::string_view text, std::string_view key, std::string_view& out) {
    std::size_t pos = 0;
    skip_ws(text, pos);
    if (pos >= text.size() || text[pos] != '{') {
        return false;
    }
    ++pos;
    skip_ws(text, pos);
    if (pos < text.size() && text[pos] == '}') {
        return false;
    }
    while (pos < text.size()) {
        std::string name;
        if (!parse_string(text, pos, name)) {
            return false;
        }
        skip_ws(text, pos);
        if (pos >= text.size() || text[pos] != ':') {
            return false;
        }
        ++pos;
        skip_ws(text, pos);
        const std::size_t start = pos;
        if (!skip_value(text, pos)) {
            return false;
        }
        const std::size_t end = pos;
        if (name == key) {
            out = text.substr(start, end - start);
            return true;
        }
        skip_ws(text, pos);
        if (pos >= text.size()) {
            return false;
        }
        const char separator = text[pos++];
        if (separator == '}') {
            return false;
        }
        if (separator != ',') {
            return false;
        }
        skip_ws(text, pos);
    }
    return false;
}

// 转义为 JSON 字符串内容（不含两侧引号）。
inline std::string escape_string(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(text.size());
    for (const char raw : text) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(kHex[c >> 4]);
                    out.push_back(kHex[c & 0x0F]);
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    return out;
}

}  // namespace fns::detail
