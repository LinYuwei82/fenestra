#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fns::updater_back::json {

// 最小 JSON DOM：只覆盖清单/状态文件所需的对象、数组、字符串、数字与布尔。
struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    std::string text;  // String 的值；Number 保留原文，交由调用方解析
    std::vector<Value> items;                          // Array 元素
    std::vector<std::pair<std::string, Value>> members; // Object 成员

    // 对象成员查找；非对象或不存在时返回 nullptr。
    const Value* find(std::string_view key) const;
};

// 解析完整 JSON 文档；语法错误或尾部残留内容时返回 nullopt。
std::optional<Value> parse(std::string_view text);

// 供状态文件输出使用的最小字符串转义。
std::string quote(std::string_view text);

}  // namespace fns::updater_back::json
