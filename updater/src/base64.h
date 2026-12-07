#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fns::updater {

// 严格 base64（RFC 4648 标准字母表＋必带填充）：信封的 payload／signature 字段用它。
// 失败＝返回 nullopt，由调用方换算成 InvalidBase64；不接受 URL-safe 变体、缺填充或尾部残留位非零。
std::optional<std::vector<std::byte>> base64_decode(std::string_view text);

std::string base64_encode(std::span<const std::byte> bytes);

}  // namespace fns::updater
