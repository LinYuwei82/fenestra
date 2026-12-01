#pragma once

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

#include "cmdgen/ast.h"

namespace fns::cmdgen {

struct ParseError {
    std::string message;
    std::size_t offset = 0;
};

// 解析标注了 FNS_COMMAND / FNS_COMMAND_ARGS 的声明与 struct 定义。
std::expected<Module, ParseError> parse_module(std::string_view source);

}  // namespace fns::cmdgen
