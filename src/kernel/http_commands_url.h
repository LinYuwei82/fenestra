#pragma once

// http 命令集的 URL/编码纯函数（http_commands.cpp 距 500 行门槛余量不足，
// 照 fs_commands 拆分先例落此）：origin 规范化、Location 解析、响应头 JSON、
// UTF-8 序列形判定。全部无状态、可表驱动单测。
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/http_transport.h"

namespace fns::kernel::http_detail {

std::string lower_ascii(std::string_view text);
bool iequals(std::string_view a, std::string_view b);

// URL → 规范 origin（scheme://host[:port]，小写、默认端口省略）；非 http(s)
// 或无主机段＝nullopt。
std::optional<std::string> origin_of(std::string_view url);

// base URL 拆规范 origin 与 path?query；非法 base＝nullopt。
std::optional<std::pair<std::string, std::string>> split_url(std::string_view url);

// 重定向 Location → 绝对 URL（去 fragment、段规范化）；空/纯 fragment/非法
// base＝nullopt。绝对 Location 原样返回，scheme 合法性交调用方白名单裁决。
std::optional<std::string> resolve_location(std::string_view base_url, std::string_view location);

// 大小写不敏感取头值（缺失＝空串）。
std::string find_header(const std::vector<HttpHeaderEntry>& headers, std::string_view name);

bool is_redirect_status(int status);

// RFC 3629 序列形判定（响应体 UTF-8 闸门）。
bool is_valid_utf8(std::string_view text);

// 响应头 → JSON 对象：同名合并，单值＝字符串、多值＝数组（set-cookie 保真）。
std::string headers_to_json(const std::vector<HttpHeaderEntry>& headers);

}  // namespace fns::kernel::http_detail
