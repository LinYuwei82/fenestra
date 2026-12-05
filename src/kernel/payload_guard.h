#pragma once

// 命令 payload 的严格 JSON 形状守卫（shell/http 命令集共用，#9）：只认顶层
// 白名单键、字符串/字符串数组/正整数四类成员形态，嵌套值整体跳过。
// 自 shell_commands.cpp 匿名段提升为内部 inline，供 http_commands.cpp 复用。
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "json_text.h"

namespace fns::kernel::detail {

// payload 顶层成员扫描：出现 allowed 之外的键即返回该键名（fs.stat 同款纪律，
// 防拼写错误静默失去效果）。调用前须已 Value::parse 通过。
inline std::optional<std::string> first_extra_field(
    std::string_view payload, std::initializer_list<std::string_view> allowed) {
    std::size_t pos = 0;
    fns::detail::skip_ws(payload, pos);
    if (pos >= payload.size() || payload[pos] != '{') {
        return std::nullopt;
    }
    ++pos;
    while (true) {
        fns::detail::skip_ws(payload, pos);
        if (pos < payload.size() && payload[pos] == '}') {
            return std::nullopt;
        }
        std::string name;
        if (!fns::detail::parse_string(payload, pos, name)) {
            return std::nullopt;
        }
        fns::detail::skip_ws(payload, pos);
        if (pos >= payload.size() || payload[pos] != ':') {
            return std::nullopt;
        }
        ++pos;
        if (!fns::detail::skip_value(payload, pos)) {
            return std::nullopt;
        }
        bool ok = false;
        for (std::string_view key : allowed) {
            if (name == key) {
                ok = true;
                break;
            }
        }
        if (!ok) {
            return name;
        }
        fns::detail::skip_ws(payload, pos);
        if (pos < payload.size() && payload[pos] == ',') {
            ++pos;
            continue;
        }
        return std::nullopt;
    }
}

// 字符串成员（严格：值必须是 JSON 字符串字面量）。
inline bool get_string(std::string_view payload, std::string_view key, std::string& out) {
    std::string_view member;
    if (!fns::detail::find_member(payload, key, member)) {
        return false;
    }
    std::size_t pos = 0;
    fns::detail::skip_ws(member, pos);
    return pos == 0 && member.size() >= 2 && member.front() == '"' &&
           fns::detail::parse_string(member, pos, out) && [&] {
               fns::detail::skip_ws(member, pos);
               return pos == member.size();
           }();
}

// 字符串数组成员（严格：元素必须全为 JSON 字符串）。
inline bool get_string_array(std::string_view payload, std::string_view key,
                             std::vector<std::string>& out) {
    std::string_view member;
    if (!fns::detail::find_member(payload, key, member)) {
        return false;
    }
    std::size_t pos = 0;
    fns::detail::skip_ws(member, pos);
    if (pos >= member.size() || member[pos] != '[') {
        return false;
    }
    ++pos;
    std::vector<std::string> items;
    fns::detail::skip_ws(member, pos);
    if (pos < member.size() && member[pos] == ']') {
        out.clear();
        return true;
    }
    while (pos < member.size()) {
        std::string item;
        if (!fns::detail::parse_string(member, pos, item)) {
            return false;
        }
        items.push_back(std::move(item));
        fns::detail::skip_ws(member, pos);
        if (pos < member.size() && member[pos] == ',') {
            ++pos;
            fns::detail::skip_ws(member, pos);
            continue;
        }
        if (pos < member.size() && member[pos] == ']') {
            out = std::move(items);
            return true;
        }
        return false;
    }
    return false;
}

// 可选整数成员：不存在＝false 且 not_present=true；存在但非纯十进制整数＝拒绝。
inline bool get_optional_int(std::string_view payload, std::string_view key, int& out,
                             bool& not_present) {
    not_present = false;
    std::string_view member;
    if (!fns::detail::find_member(payload, key, member)) {
        not_present = true;
        return false;
    }
    std::size_t pos = 0;
    fns::detail::skip_ws(member, pos);
    const std::size_t begin = pos;
    while (pos < member.size() && member[pos] >= '0' && member[pos] <= '9') {
        ++pos;
    }
    const std::size_t digits = pos - begin;
    fns::detail::skip_ws(member, pos);
    // 非纯整数、超 7 位（远超合理 ms）或值域外＝拒绝（负号天然落在「非纯整数」）。
    if (pos != member.size() || digits == 0 || digits > 7) {
        return false;
    }
    const long long value =
        std::strtoll(std::string(member.substr(begin, digits)).c_str(), nullptr, 10);
    if (value <= 0 || value > 600000) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

}  // namespace fns::kernel::detail
