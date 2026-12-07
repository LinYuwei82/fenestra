#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace fns::updater_back {

using Sha256Digest = std::array<std::uint8_t, 32>;

// FIPS 180-4 SHA-256。
Sha256Digest sha256(std::span<const std::byte> data) noexcept;

// 直接返回 64 位小写十六进制摘要。
std::string sha256_hex(std::string_view data);

// 增量 SHA-256：分块下载时可边写边算，无需整包驻留内存。
// hex_digest() 会完成填充并输出小写十六进制，之后不应再 update。
class Sha256Stream {
   public:
    Sha256Stream() = default;

    void update(std::span<const std::byte> data) noexcept;
    Sha256Digest digest() noexcept;
    std::string hex_digest() noexcept;

   private:
    void compress(const std::uint8_t* block) noexcept;

    std::array<std::uint32_t, 8> state_ = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                           0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    std::array<std::uint8_t, 64> block_{};
    std::size_t block_used_ = 0;
    std::uint64_t total_bytes_ = 0;
};

}  // namespace fns::updater_back
