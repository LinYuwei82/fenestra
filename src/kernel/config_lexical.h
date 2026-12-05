// config 解析的内部共享工具（非公开头）：自 config.cpp 拆出以满足 500 行闸门。
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/config.h"

namespace fns::kernel::detail {

std::string_view trim(std::string_view text);
std::string unquote(std::string_view value);
bool parse_bool(std::string_view value, bool& out);
bool parse_int(std::string_view value, int& out);
std::string_view strip_comment(std::string_view value);
std::vector<std::string> parse_list(std::string_view value);
ConfigError make_error(ConfigErrorKind kind, std::size_t line, std::string message);
bool is_known_section(std::string_view section);
bool is_public_key_valid(std::string_view key);
std::string strip_ed25519_prefix(std::string key);
bool is_identifier_valid(std::string_view text);
bool is_format_valid(std::string_view format);

// [http] 节解析（config.cpp 距 500 行门槛余量不足，落此）：allowed_hosts
// 逐条经 normalize_connect_origin 规范化后入表；max_response_bytes 需正整数。
// 未知键与非法值返回带行号的 ConfigError。
std::expected<void, ConfigError> parse_http_section(std::string_view key, std::string_view value,
                                                    std::size_t line_number, AppConfig& config);

}  // namespace fns::kernel::detail
