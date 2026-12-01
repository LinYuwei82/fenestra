#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fns::ipc {

// 标准 Base64（含 '=' 填充）：用于把二进制帧承载在 WebView 的文本消息通道上。
std::string base64_encode(std::span<const std::byte> data);

// 解码失败（长度非法、字符越界或填充错误）返回空。
std::optional<std::vector<std::byte>> base64_decode(std::string_view text);

}  // namespace fns::ipc
