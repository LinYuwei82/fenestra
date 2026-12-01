#pragma once

#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/updater/error.h"

namespace fns::updater {

// 小写十六进制编码。
std::string encode_hex(std::span<const std::byte> bytes);

// 十六进制解码；长度为奇数或含非法字符时返回 nullopt。
std::optional<std::vector<std::byte>> decode_hex(std::string_view hex);

// 用 Ed25519 校验 message 的签名；签名不合法返回 false。
// 仅当后端缺少 Ed25519 能力（或参数长度非法以外的问题）时返回 CryptoUnavailable。
std::expected<bool, UpdateError> verify_ed25519(std::span<const std::byte> message,
                                                std::span<const std::byte> signature,
                                                std::span<const std::byte> public_key);

// 用 Ed25519 私钥（TweetNaCl 约定的 64 字节 seed||public_key）对 message 生成 64 字节签名。
// 私钥长度不为 64 时返回 InvalidKey。
std::expected<std::vector<std::byte>, UpdateError> sign_ed25519(
    std::span<const std::byte> message, std::span<const std::byte> secret_key);

}  // namespace fns::updater
