#include "cmdgen/type_map.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <vector>

namespace fns::cmdgen {
namespace {

std::string trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

bool starts_with(const std::string& text, std::string_view prefix) {
    return text.size() >= prefix.size() &&
           text.compare(0, prefix.size(), prefix) == 0;
}

bool ends_with(const std::string& text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool all_identifier(const std::string& text) {
    if (text.empty()) {
        return false;
    }
    const auto first = static_cast<unsigned char>(text[0]);
    if (!(std::isalpha(first) || text[0] == '_')) {
        return false;
    }
    for (char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '_')) {
            return false;
        }
    }
    return true;
}

}  // namespace

// 取最外层 <...> 中的内容。
std::string template_inner(const std::string& type) {
    const std::size_t open = type.find('<');
    const std::size_t close = type.rfind('>');
    if (open == std::string::npos || close == std::string::npos || close <= open) {
        return {};
    }
    return type.substr(open + 1, close - open - 1);
}

std::vector<std::string> split_top_level(const std::string& text) {
    std::vector<std::string> parts;
    std::string current;
    int angle = 0;
    int paren = 0;
    for (char c : text) {
        if (c == '<') {
            ++angle;
        } else if (c == '>') {
            if (angle > 0) {
                --angle;
            }
        } else if (c == '(') {
            ++paren;
        } else if (c == ')') {
            if (paren > 0) {
                --paren;
            }
        } else if (c == ',' && angle == 0 && paren == 0) {
            parts.push_back(trim(current));
            current.clear();
            continue;
        }
        current.push_back(c);
    }
    if (!trim(current).empty()) {
        parts.push_back(trim(current));
    }
    return parts;
}

std::string strip_cv_ref(std::string type) {
    std::string result = trim(type);
    bool changed = true;
    while (changed && !result.empty()) {
        changed = false;
        if (!result.empty() && result.back() == '&') {
            result.pop_back();
            result = trim(result);
            changed = true;
        }
        if (ends_with(result, " const")) {
            result.erase(result.size() - 6);
            result = trim(result);
            changed = true;
        }
        if (starts_with(result, "const ")) {
            result.erase(0, 6);
            result = trim(result);
            changed = true;
        }
    }
    return result;
}

bool is_expected(const std::string& cpp_type) {
    return starts_with(strip_cv_ref(cpp_type), "std::expected<");
}

bool is_command_context_type(const std::string& stripped_type) {
    static const char* const kNames[] = {
        "CommandContext", "kernel::CommandContext", "fns::kernel::CommandContext",
        "::fns::kernel::CommandContext", "fns::CommandContext", "::fns::CommandContext",
    };
    for (const char* name : kNames) {
        if (stripped_type == name) {
            return true;
        }
    }
    return false;
}

std::string expected_value_type(const std::string& cpp_type) {
    const std::string base = strip_cv_ref(cpp_type);
    if (!starts_with(base, "std::expected<")) {
        return base;
    }
    const auto args = split_top_level(template_inner(base));
    return args.empty() ? base : args.front();
}

std::string expected_error_type(const std::string& cpp_type) {
    const std::string base = strip_cv_ref(cpp_type);
    if (!starts_with(base, "std::expected<")) {
        return {};
    }
    const auto args = split_top_level(template_inner(base));
    return args.size() >= 2 ? args[1] : std::string();
}

std::optional<std::string> to_ts_type(const std::string& cpp_type) {
    const std::string type = strip_cv_ref(cpp_type);

    if (type == "void") return "void";
    if (type == "std::string" || type == "std::string_view") return "string";
    if (type == "bool") return "boolean";
    if (type == "float" || type == "double") return "number";
    if (type == "int" || type == "short" || type == "int32_t" || type == "std::int32_t" ||
        type == "uint32_t" || type == "std::uint32_t" ||
        type == "std::uint8_t" || type == "uint8_t") {
        return "number";
    }
    // 64 位（含 size_t：受支持平台上均 8 字节）映射 string，与运行时
    // Value::from 的带引号口径配对（docs/cmdgen-serialization.md §3）。
    // long / unsigned long 宽度随平台变化，此处一律不映射，validator 定向拒绝。
    if (type == "int64_t" || type == "std::int64_t" ||
        type == "uint64_t" || type == "std::uint64_t" ||
        type == "std::size_t" || type == "size_t" ||
        type == "long long" || type == "unsigned long long") {
        return "string";  // 避免 JS 超过 2^53 的精度丢失
    }
    if (type == "std::span<const std::byte>" || type == "std::span<std::byte>") {
        return "Uint8Array";
    }

    if (starts_with(type, "std::expected<")) {
        return to_ts_type(expected_value_type(type));
    }
    if (starts_with(type, "std::optional<")) {
        auto inner = to_ts_type(template_inner(type));
        if (!inner) return std::nullopt;
        // 缺省值序列化为 JSON null，与 parse 结果一致；undefined 会撒谎。
        return *inner + " | null";
    }
    if (starts_with(type, "std::vector<")) {
        auto inner = to_ts_type(template_inner(type));
        if (!inner) return std::nullopt;
        return *inner + "[]";
    }
    if (starts_with(type, "std::map<") || starts_with(type, "std::unordered_map<")) {
        const auto args = split_top_level(template_inner(type));
        if (args.size() != 2) return std::nullopt;
        auto value = to_ts_type(args[1]);
        if (!value) return std::nullopt;
        return "Record<string, " + *value + ">";
    }

    if (all_identifier(type)) {
        return type;  // 视为结构体接口名
    }
    return std::nullopt;
}

bool is_narrow_scalar_type(std::string_view base) {
    static const char* const kNames[] = {
        "std::string",      "std::string_view", "bool",
        "double",           "float",            "int",
        "short",            "int32_t",          "std::int32_t",
        "uint32_t",         "std::uint32_t",    "std::uint8_t",
        "uint8_t",          "int16_t",          "std::int16_t",
        "uint16_t",         "std::uint16_t",
    };
    return std::any_of(std::begin(kNames), std::end(kNames),
                       [&](const char* n) { return base == n; });
}

bool is_64bit_scalar_type(std::string_view base) {
    static const char* const kNames[] = {
        "int64_t",   "std::int64_t", "uint64_t",         "std::uint64_t",
        "std::size_t", "size_t",     "long long",        "unsigned long long",
    };
    return std::any_of(std::begin(kNames), std::end(kNames),
                       [&](const char* n) { return base == n; });
}

bool is_platform_long_type(std::string_view base) {
    return base == "long" || base == "unsigned long";
}

std::string to_camel(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    bool upper_next = false;
    for (char c : name) {
        if (c == '_') {
            upper_next = true;
            continue;
        }
        if (upper_next) {
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            upper_next = false;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace fns::cmdgen
