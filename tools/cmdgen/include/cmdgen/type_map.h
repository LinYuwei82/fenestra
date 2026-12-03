#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace fns::cmdgen {

// 去掉 const 限定与引用，得到用于模板实例化的基础类型。
std::string strip_cv_ref(std::string type);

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

// snake_case -> camelCase。
std::string to_camel(std::string_view name);

}  // namespace fns::cmdgen
