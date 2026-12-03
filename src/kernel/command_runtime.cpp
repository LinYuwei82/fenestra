#include "fns/command_runtime.h"

#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "json_text.h"

namespace fns {
namespace {

constexpr std::string_view kNull = "null";

using detail::escape_string;
using detail::find_member;
using detail::is_space;
using detail::parse_string;
using detail::skip_number;
using detail::skip_value;
using detail::skip_ws;

[[noreturn]] void throw_missing(std::string_view key) {
    throw std::runtime_error("missing key: " + std::string(key));
}

[[noreturn]] void throw_type(std::string_view key) {
    throw std::runtime_error("type mismatch for key: " + std::string(key));
}

}  // namespace

Value::Value(std::string text, bool is_error, bool json_text)
    : text_(std::move(text)), error_(is_error), json_text_(json_text) {}

std::optional<Value> Value::parse(std::string_view json) {
    std::size_t begin = 0;
    std::size_t end = json.size();
    while (begin < end && is_space(json[begin])) {
        ++begin;
    }
    while (end > begin && is_space(json[end - 1])) {
        --end;
    }
    if (begin == end) {
        return std::nullopt;
    }

    std::size_t pos = begin;
    if (!skip_value(json, pos)) {
        return std::nullopt;
    }
    skip_ws(json, pos);
    if (pos != json.size()) {
        return std::nullopt;
    }
    return Value(std::string(json.substr(begin, end - begin)), false);
}

Value Value::from(std::string_view text) { return Value("\"" + escape_string(text) + "\"", false); }

Value Value::from(const std::string& text) { return from(std::string_view(text)); }

Value Value::from(const char* text) { return from(std::string_view(text)); }

Value Value::from(bool value) { return Value(value ? "true" : "false", false); }

Value Value::from(double value) {
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec != std::errc{}) {
        return Value("null", false);
    }
    return Value(std::string(buffer, result.ptr), false);
}

Value Value::error(const Error& error) {
    return Value("{\"error\":\"" + escape_string(error.message) + "\"}", true);
}

bool Value::is_error() const { return error_; }

std::string Value::error_message() const {
    if (!error_) {
        return {};
    }
    std::string_view raw;
    if (!find_member(text_, "error", raw)) {
        return {};
    }
    std::string message;
    std::size_t pos = 0;
    if (!parse_string(raw, pos, message)) {
        return {};
    }
    return message;
}

std::string Value::to_json() const {
    if (error_ || json_text_) {
        return text_;
    }
    // 字符串值取解码后的内容：内核回包按文本回传，避免前端收到双重编码。
    std::size_t pos = 0;
    skip_ws(text_, pos);
    if (pos < text_.size() && text_[pos] == '"') {
        std::string decoded;
        if (parse_string(text_, pos, decoded)) {
            skip_ws(text_, pos);
            if (pos == text_.size()) {
                return decoded;
            }
        }
    }
    return text_;
}

Value::View Value::view() const { return View(text_); }

Value::View Value::View::at(std::string_view key) const {
    std::string_view raw;
    if (!find_member(text_, key, raw)) {
        return View(kNull);
    }
    return View(raw);
}

std::string Value::View::require_string(std::string_view key) const {
    std::string_view raw;
    if (!find_member(text_, key, raw)) {
        throw_missing(key);
    }
    std::size_t pos = 0;
    skip_ws(raw, pos);
    std::string out;
    if (!parse_string(raw, pos, out)) {
        throw_type(key);
    }
    skip_ws(raw, pos);
    if (pos != raw.size()) {
        throw_type(key);
    }
    return out;
}

int Value::View::require_int(std::string_view key) const {
    std::string_view raw;
    if (!find_member(text_, key, raw)) {
        throw_missing(key);
    }
    std::size_t pos = 0;
    skip_ws(raw, pos);
    const std::size_t start = pos;
    if (pos < raw.size() && raw[pos] == '-') {
        ++pos;
    }
    const std::size_t digits = pos;
    while (pos < raw.size() && raw[pos] >= '0' && raw[pos] <= '9') {
        ++pos;
    }
    if (pos == digits) {
        throw_type(key);
    }
    const std::size_t end = pos;
    skip_ws(raw, pos);
    if (pos != raw.size()) {
        throw_type(key);
    }

    int value = 0;
    const auto result = std::from_chars(raw.data() + start, raw.data() + end, value);
    if (result.ec != std::errc{} || result.ptr != raw.data() + end) {
        throw_type(key);
    }
    return value;
}

bool Value::View::require_bool(std::string_view key) const {
    std::string_view raw;
    if (!find_member(text_, key, raw)) {
        throw_missing(key);
    }
    std::size_t pos = 0;
    skip_ws(raw, pos);
    if (raw.compare(pos, 4, "true") == 0) {
        pos += 4;
        skip_ws(raw, pos);
        if (pos == raw.size()) {
            return true;
        }
    } else if (raw.compare(pos, 5, "false") == 0) {
        pos += 5;
        skip_ws(raw, pos);
        if (pos == raw.size()) {
            return false;
        }
    }
    throw_type(key);
}

double Value::View::require_double(std::string_view key) const {
    std::string_view raw;
    if (!find_member(text_, key, raw)) {
        throw_missing(key);
    }
    std::size_t pos = 0;
    skip_ws(raw, pos);
    const std::size_t begin = pos;
    if (!skip_number(raw, pos)) {
        throw_type(key);
    }
    const std::size_t end = pos;
    skip_ws(raw, pos);
    if (pos != raw.size()) {
        throw_type(key);
    }

    // Apple libc++ 的浮点 from_chars 直到 macOS 26 才可用，这里用 strtod 保持可移植。
    const std::string token(raw.substr(begin, end - begin));
    char* parse_end = nullptr;
    const double value = std::strtod(token.c_str(), &parse_end);
    if (parse_end != token.c_str() + token.size()) {
        throw_type(key);
    }
    return value;
}

}  // namespace fns
