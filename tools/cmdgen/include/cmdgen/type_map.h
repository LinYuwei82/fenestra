#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fns::cmdgen {

// 去掉 const 限定与引用，得到用于模板实例化的基础类型。
std::string strip_cv_ref(std::string type);

// 取最外层 <...> 中的内容；无模板参数时返回空串。
std::string template_inner(const std::string& type);

// 按顶层逗号切分模板参数列表（跳过 <>() 内部）。
std::vector<std::string> split_top_level(const std::string& text);

// C++ 类型到 TypeScript 类型的映射；不支持时返回 nullopt。
std::optional<std::string> to_ts_type(const std::string& cpp_type);

// 是否为 std::expected<...>。
bool is_expected(const std::string& cpp_type);

// 取 std::expected<T, E> 中的 T；非 expected 时返回原类型。
std::string expected_value_type(const std::string& cpp_type);

// 取 std::expected<T, E> 中的 E；非 expected 或参数不足时返回空串。
std::string expected_error_type(const std::string& cpp_type);

// 是否为命令上下文参数类型（fns::kernel::CommandContext 及其常见限定名）。
bool is_command_context_type(const std::string& stripped_type);

// —— 返回值聚合序列化支持矩阵（docs/cmdgen-serialization.md），validator / emitter 共用 ——

// string/bool/32 位内整型/float/double：出裸 JSON 标量文本。
bool is_narrow_scalar_type(std::string_view base);

// int64/uint64/size_t/long long 系：出带引号 JSON 串，TS 侧为 string。
bool is_64bit_scalar_type(std::string_view base);

// long/unsigned long：宽度随平台变化，一律拒绝。
bool is_platform_long_type(std::string_view base);

// snake_case -> camelCase。
std::string to_camel(std::string_view name);

}  // namespace fns::cmdgen
