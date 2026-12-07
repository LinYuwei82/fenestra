#include "json.h"

#include <cstddef>
#include <string>

namespace fns::updater::json {
namespace {

// 嵌套上限：清单与状态文件都是「浅」文档，超深只可能是攻击或损坏。
// 递归下降每层一个栈帧，没有上限时敌意输入会把解析变成崩溃。
constexpr int kMaxDepth = 32;

class Parser {
   public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::optional<Value> document() {
        skip_space();
        auto value = parse_value(0);
        if (!value) {
            return std::nullopt;
        }
        skip_space();
        if (cursor_ != text_.size()) {
            return std::nullopt;  // 尾部残留
        }
        return value;
    }

   private:
    bool eof() const noexcept { return cursor_ >= text_.size(); }
    char peek() const noexcept { return text_[cursor_]; }

    void skip_space() {
        while (!eof()) {
            switch (peek()) {
                case ' ':
                case '\t':
                case '\n':
                case '\r':
                    ++cursor_;
                    break;
                default:
                    return;
            }
        }
    }

    bool consume(char expected) {
        if (eof() || peek() != expected) {
            return false;
        }
        ++cursor_;
        return true;
    }

    std::optional<Value> parse_value(int depth) {
        if (depth > kMaxDepth) {
            return std::nullopt;
        }
        if (eof()) {
            return std::nullopt;
        }
        switch (peek()) {
            case '{':
                return parse_object(depth);
            case '[':
                return parse_array(depth);
            case '"': {
                auto text = parse_string();
                if (!text) {
                    return std::nullopt;
                }
                Value value;
                value.type = Value::Type::String;
                value.text = std::move(*text);
                return value;
            }
            case 't':
                return parse_literal("true", Value::Type::Bool, true);
            case 'f':
                return parse_literal("false", Value::Type::Bool, false);
            case 'n':
                return parse_literal("null", Value::Type::Null, false);
            default:
                return parse_number();
        }
    }

    std::optional<Value> parse_literal(std::string_view literal, Value::Type type, bool boolean) {
        if (text_.substr(cursor_, literal.size()) != literal) {
            return std::nullopt;
        }
        cursor_ += literal.size();
        Value value;
        value.type = type;
        value.boolean = boolean;
        return value;
    }

    std::optional<Value> parse_number() {
        const std::size_t start = cursor_;
        consume('-');
        if (eof()) {
            return std::nullopt;
        }
        if (peek() == '0') {
            ++cursor_;
        } else if (peek() >= '1' && peek() <= '9') {
            while (!eof() && peek() >= '0' && peek() <= '9') {
                ++cursor_;
            }
        } else {
            return std::nullopt;
        }
        if (!eof() && peek() == '.') {
            ++cursor_;
            std::size_t digits = 0;
            while (!eof() && peek() >= '0' && peek() <= '9') {
                ++cursor_;
                ++digits;
            }
            if (digits == 0) {
                return std::nullopt;
            }
        }
        if (!eof() && (peek() == 'e' || peek() == 'E')) {
            ++cursor_;
            if (!eof() && (peek() == '+' || peek() == '-')) {
                ++cursor_;
            }
            std::size_t digits = 0;
            while (!eof() && peek() >= '0' && peek() <= '9') {
                ++cursor_;
                ++digits;
            }
            if (digits == 0) {
                return std::nullopt;
            }
        }
        if (cursor_ == start) {
            return std::nullopt;
        }
        Value value;
        value.type = Value::Type::Number;
        value.text = std::string(text_.substr(start, cursor_ - start));
        return value;
    }

    // 追加一个 UTF-8 码点；孤立代理与超出 U+10FFFF 视为非法。
    bool append_codepoint(std::string& out, unsigned int cp) {
        if (cp >= 0xD800 && cp <= 0xDFFF) {
            return false;  // 落单代理（配对在 parse_string 里处理）
        }
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
            return true;
        }
        if (cp > 0x10FFFF) {
            return false;
        }
        if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            return true;
        }
        if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            return true;
        }
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        return true;
    }

    bool parse_hex4(unsigned int& out) {
        if (text_.size() - cursor_ < 4) {
            return false;
        }
        unsigned int value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[cursor_ + static_cast<std::size_t>(i)];
            unsigned int digit = 0;
            if (c >= '0' && c <= '9') {
                digit = static_cast<unsigned int>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = static_cast<unsigned int>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                digit = static_cast<unsigned int>(c - 'A' + 10);
            } else {
                return false;
            }
            value = (value << 4) | digit;
        }
        cursor_ += 4;
        out = value;
        return true;
    }

    std::optional<std::string> parse_string() {
        if (!consume('"')) {
            return std::nullopt;
        }
        std::string out;
        while (true) {
            if (eof()) {
                return std::nullopt;
            }
            const char c = peek();
            ++cursor_;
            if (c == '"') {
                return out;
            }
            if (c == '\0') {
                return std::nullopt;  // 裸 NUL
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return std::nullopt;  // 控制字符必须转义
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (eof()) {
                return std::nullopt;
            }
            const char esc = peek();
            ++cursor_;
            switch (esc) {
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
                    unsigned int cp = 0;
                    if (!parse_hex4(cp)) {
                        return std::nullopt;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        // 前导代理：必须紧跟 \uDC00-\uDFff。
                        if (text_.size() - cursor_ < 2 || text_[cursor_] != '\\' ||
                            text_[cursor_ + 1] != 'u') {
                            return std::nullopt;
                        }
                        cursor_ += 2;
                        unsigned int low = 0;
                        if (!parse_hex4(low) || low < 0xDC00 || low > 0xDFFF) {
                            return std::nullopt;
                        }
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                    }
                    if (!append_codepoint(out, cp)) {
                        return std::nullopt;
                    }
                    break;
                }
                default:
                    return std::nullopt;
            }
        }
    }

    std::optional<Value> parse_array(int depth) {
        if (!consume('[')) {
            return std::nullopt;
        }
        Value value;
        value.type = Value::Type::Array;
        skip_space();
        if (consume(']')) {
            return value;
        }
        while (true) {
            auto item = parse_value(depth + 1);
            if (!item) {
                return std::nullopt;
            }
            value.items.push_back(std::move(*item));
            skip_space();
            if (consume(',')) {
                skip_space();
                continue;
            }
            return consume(']') ? std::optional<Value>{std::move(value)} : std::nullopt;
        }
    }

    std::optional<Value> parse_object(int depth) {
        if (!consume('{')) {
            return std::nullopt;
        }
        Value value;
        value.type = Value::Type::Object;
        skip_space();
        if (consume('}')) {
            return value;
        }
        while (true) {
            skip_space();
            auto key = parse_string();
            if (!key) {
                return std::nullopt;
            }
            skip_space();
            if (!consume(':')) {
                return std::nullopt;
            }
            skip_space();
            auto item = parse_value(depth + 1);
            if (!item) {
                return std::nullopt;
            }
            // 重复键＝同一字段两种说法，清单场景下必须歧义为零。
            for (const auto& member : value.members) {
                if (member.first == *key) {
                    return std::nullopt;
                }
            }
            value.members.emplace_back(std::move(*key), std::move(*item));
            skip_space();
            if (consume(',')) {
                continue;
            }
            return consume('}') ? std::optional<Value>{std::move(value)} : std::nullopt;
        }
    }

    std::string_view text_;
    std::size_t cursor_ = 0;
};

}  // namespace

const Value* Value::find(std::string_view key) const {
    if (type != Type::Object) {
        return nullptr;
    }
    for (const auto& member : members) {
        if (member.first == key) {
            return &member.second;
        }
    }
    return nullptr;
}

std::optional<Value> parse(std::string_view text) {
    Parser parser(text);
    return parser.document();
}

std::string quote(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char c : text) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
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
                if (static_cast<unsigned char>(c) < 0x20) {
                    static constexpr char kHex[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(kHex[(static_cast<unsigned char>(c) >> 4) & 0x0F]);
                    out.push_back(kHex[static_cast<unsigned char>(c) & 0x0F]);
                } else {
                    out.push_back(c);
                }
        }
    }
    out.push_back('"');
    return out;
}

std::optional<std::string_view> as_string(const Value& value) {
    if (value.type != Value::Type::String) {
        return std::nullopt;
    }
    return std::string_view{value.text};
}

// 只接受无符号十进制整数：序号与体积不允许小数、指数或负数形态。
std::optional<std::uint64_t> as_uint(const Value& value) {
    if (value.type != Value::Type::Number || value.text.empty()) {
        return std::nullopt;
    }
    std::uint64_t out = 0;
    for (const char c : value.text) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        const unsigned digit = static_cast<unsigned>(c - '0');
        if (out > (0xFFFFFFFFFFFFFFFFull - digit) / 10ull) {
            return std::nullopt;  // 溢出即判非法，不静默回绕
        }
        out = out * 10ull + digit;
    }
    // 前导零（"007"）不是本发布链会产出的形态，接受它等于接受两种写法表示同一序号。
    if (value.text.size() > 1 && value.text.front() == '0') {
        return std::nullopt;
    }
    return out;
}

std::optional<bool> as_bool(const Value& value) {
    if (value.type != Value::Type::Bool) {
        return std::nullopt;
    }
    return value.boolean;
}

std::optional<std::string_view> required_string(const Value& node, std::string_view key,
                                                bool& invalid) {
    const auto* value = node.find(key);
    if (value == nullptr) {
        invalid = true;
        return std::nullopt;
    }
    auto text = as_string(*value);
    if (!text) {
        invalid = true;
        return std::nullopt;
    }
    return text;
}

std::optional<std::string_view> optional_string(const Value& node, std::string_view key,
                                                bool& invalid) {
    const auto* value = node.find(key);
    if (value == nullptr) {
        return std::nullopt;
    }
    auto text = as_string(*value);
    if (!text) {
        invalid = true;
        return std::nullopt;
    }
    return text;
}

std::optional<std::uint64_t> optional_uint(const Value& node, std::string_view key, bool& invalid) {
    const auto* value = node.find(key);
    if (value == nullptr) {
        return std::nullopt;
    }
    auto number = as_uint(*value);
    if (!number) {
        invalid = true;
        return std::nullopt;
    }
    return number;
}

}  // namespace fns::updater::json
