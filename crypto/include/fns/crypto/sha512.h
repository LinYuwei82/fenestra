#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fns::crypto {

inline constexpr std::size_t kSha512DigestSize = 64;

// 流式 SHA-512（FIPS 180-5）。下载路径按块喂数据、边下边算，避免为校验而重读整包。
// 一次实例只用于一条消息：finish 之后不得再 update 或重复 finish。
class Sha512 {
public:
    Sha512() { reset(); }

    void update(std::span<const std::byte> data);
    std::array<std::byte, kSha512DigestSize> finish();

    // 复用同一实例重算下一条消息（下载器在「服务端忽略 Range 回全量」时需要清空重来）。
    void reset();

private:
    void compress(std::span<const std::byte, 128> block);

    std::array<std::uint64_t, 8> state_{};
    std::array<std::byte, 128> buffer_{};
    std::uint64_t bytes_ = 0;
    std::size_t buffered_ = 0;
};

// 一次性摘要，等价于 update ＋ finish。
std::array<std::byte, kSha512DigestSize> sha512(std::span<const std::byte> data);

}  // namespace fns::crypto
