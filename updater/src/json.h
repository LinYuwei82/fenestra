#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fns::updater::json {

// v2 内部最小 JSON DOM：只覆盖清单信封与状态文件所需形态。
// 数字保留原文（uint64 序号/体积不能被 double 抹掉低位），字符串保留解码后的 UTF-8 原文。
// 本头不对模块外暴露：清单字段语义在 manifest.h。
struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    std::string text;  // String 的值；Number 的原文
    std::vector<Value> items;                            // Array 元素
    std::vector<std::pair<std::string, Value>> members;  // Object 成员（保序）

    const Value* find(std::string_view key) const;
};

// 解析完整 JSON 文档。语法错误、尾部残留、嵌套超深或非 UTF-8 转义一律返回 nullopt。
// 输入来自服务端（验签前后都会解析），因此宁严勿宽：不接受 NaN/Infinity/注释/重复键以外宽松语法。
std::optional<Value> parse(std::string_view text);

// 状态文件写出用的最小字符串转义。
std::string quote(std::string_view text);

// 对象成员查找与标量取值辅助（失败＝形态不符，由调用方换算成清单错误码）。
std::optional<std::string_view> as_string(const Value& value);
std::optional<std::uint64_t> as_uint(const Value& value);
std::optional<bool> as_bool(const Value& value);

// 必填字符串成员：缺失或类型不符都置 invalid 并返回 nullopt。
std::optional<std::string_view> required_string(const Value& node, std::string_view key,
                                                bool& invalid);

// 可选字符串／无符号整数成员：成员不存在返回 nullopt 且不算错；存在但类型不符置 invalid。
std::optional<std::string_view> optional_string(const Value& node, std::string_view key,
                                                bool& invalid);
std::optional<std::uint64_t> optional_uint(const Value& node, std::string_view key, bool& invalid);

}  // namespace fns::updater::json
