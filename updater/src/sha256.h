#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace fns::updater {

using Sha256Digest = std::array<std::uint8_t, 32>;

// FIPS 180-4 SHA-256。
Sha256Digest sha256(std::span<const std::byte> data) noexcept;

// 直接返回 64 位小写十六进制摘要。
std::string sha256_hex(std::string_view data);

}  // namespace fns::updater
