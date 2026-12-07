#pragma once

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/updater_back/error.h"

namespace fns::updater_back {

// 标准 base64 编码（带 '=' 填充）。
std::string base64_encode(std::span<const std::byte> data);

// 标准 base64 解码；含非法字符或长度错误时返回 InvalidBase64。
std::expected<std::vector<std::byte>, UpdateError> base64_decode(std::string_view text);

}  // namespace fns::updater_back
