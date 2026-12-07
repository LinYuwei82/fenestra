#include "json.h"

#include <cstdint>

namespace fns::updater_back::json {
namespace {

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::optional<Value> parse_document() {
        auto value = parse_value(0);
        if (!value) {
            return std::nullopt;
        }
        skip_whitespace();
        if (pos_ != text_.size()) {
            return std::nullopt;  // 尾部有多余内容
        }
        return value;
    }

private:
    static constexpr int kMaxDepth = 32;

    bool eof() const noexcept { return pos_ >= text_.size(); }

    char peek() const noexcept { return text_[pos_]; }

    void skip_whitespace() noexcept {
        while (!eof()) {
            const char c = peek();
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                break;
            }
            ++pos_;
        }
    }

    bool consume(char expected) noexcept {
        skip_whitespace();
        if (eof() || peek() != expected) {
            return false;
        }
        ++pos_;
        return true;
    }

    std::optional<Value> parse_value(int depth) {
        if (depth > kMaxDepth) {
            return std::nullopt;
        }
        skip_whitespace();
        if (eof()) {
            return std::nullopt;
        }
        switch (peek()) {
            case '{': return parse_object(depth);
            case '[': return parse_array(depth);
            case '"': {
                Value value;
                value.type = Value::Type::String;
                auto text = parse_string();
                if (!text) {
                    return std::nullopt;
                }
                value.text = std::move(*text);
                return value;
            }
            case 't': return parse_literal("true", true);
            case 'f': return parse_literal("false", false);
            case 'n': return parse_null();
            default: return parse_number();
        }
    }

    std::optional<Value> parse_object(int depth) {
        ++pos_;  // '{'
        Value value;
        value.type = Value::Type::Object;

        skip_whitespace();
        if (!eof() && peek() == '}') {
            ++pos_;
            return value;
        }
        while (true) {
            skip_whitespace();
            if (eof() || peek() != '"') {
                return std::nullopt;
            }
            auto key = parse_string();
            if (!key) {
                return std::nullopt;
            }
            if (!consume(':')) {
                return std::nullopt;
            }
            auto member = parse_value(depth + 1);
            if (!member) {
                return std::nullopt;
            }
            value.members.emplace_back(std::move(*key), std::move(*member));
            skip_whitespace();
            if (eof()) {
                return std::nullopt;
            }
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                return value;
            }
            return std::nullopt;
        }
    }

    std::optional<Value> parse_array(int depth) {
        ++pos_;  // '['
        Value value;
        value.type = Value::Type::Array;

        skip_whitespace();
        if (!eof() && peek() == ']') {
            ++pos_;
            return value;
        }
        while (true) {
            auto item = parse_value(depth + 1);
            if (!item) {
                return std::nullopt;
            }
            value.items.push_back(std::move(*item));
            skip_whitespace();
            if (eof()) {
                return std::nullopt;
            }
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                return value;
            }
            return std::nullopt;
        }
    }

    static void append_utf8(std::string& out, std::uint32_t cp) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(std::uint32_t& out) noexcept {
        if (pos_ + 4 > text_.size()) {
            return false;
        }
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_ + static_cast<std::size_t>(i)];
            std::uint32_t digit = 0;
            if (c >= '0' && c <= '9') {
                digit = static_cast<std::uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = static_cast<std::uint32_t>(c - 'a') + 10;
            } else if (c >= 'A' && c <= 'F') {
                digit = static_cast<std::uint32_t>(c - 'A') + 10;
            } else {
                return false;
            }
            out = (out << 4) | digit;
        }
        pos_ += 4;
        return true;
    }

    std::optional<std::string> parse_string() {
        ++pos_;  // 开头的双引号
        std::string out;
        while (!eof()) {
            const char c = text_[pos_++];
            if (c == '"') {
                return out;
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (eof()) {
                return std::nullopt;
            }
            const char escape = text_[pos_++];
            switch (escape) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp = 0;
                    if (!parse_hex4(cp)) {
                        return std::nullopt;
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: return std::nullopt;
            }
        }
        return std::nullopt;  // 未闭合
    }

    std::optional<Value> parse_number() {
        const std::size_t start = pos_;
        if (!eof() && peek() == '-') {
            ++pos_;
        }
        while (!eof() && peek() >= '0' && peek() <= '9') {
            ++pos_;
        }
        if (!eof() && peek() == '.') {
            ++pos_;
            while (!eof() && peek() >= '0' && peek() <= '9') {
                ++pos_;
            }
        }
        if (!eof() && (peek() == 'e' || peek() == 'E')) {
            ++pos_;
            if (!eof() && (peek() == '+' || peek() == '-')) {
                ++pos_;
            }
            while (!eof() && peek() >= '0' && peek() <= '9') {
                ++pos_;
            }
        }
        if (pos_ == start) {
            return std::nullopt;
        }
        Value value;
        value.type = Value::Type::Number;
        value.text = std::string(text_.substr(start, pos_ - start));
        return value;
    }

    std::optional<Value> parse_literal(std::string_view literal, bool boolean) {
        if (text_.substr(pos_, literal.size()) != literal) {
            return std::nullopt;
        }
        pos_ += literal.size();
        Value value;
        value.type = Value::Type::Bool;
        value.boolean = boolean;
        return value;
    }

    std::optional<Value> parse_null() {
        if (text_.substr(pos_, 4) != "null") {
            return std::nullopt;
        }
        pos_ += 4;
        return Value{};
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

}  // namespace

const Value* Value::find(std::string_view key) const {
    if (type != Type::Object) {
        return nullptr;
    }
    for (const auto& [name, value] : members) {
        if (name == key) {
            return &value;
        }
    }
    return nullptr;
}

std::optional<Value> parse(std::string_view text) {
    Parser parser(text);
    return parser.parse_document();
}

std::string quote(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

}  // namespace fns::updater_back::json
