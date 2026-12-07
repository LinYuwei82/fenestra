// SHA-512（FIPS 180-5）纯标准实现：更新器下载校验、fns-sign 与插件校验共用同一算法根。
// 常量由前 80 个素数的立方根小数部分、初始值由前 8 个素数的平方根小数部分生成，
// 与规范表逐位相同；正确性以规范测试向量与流式/一次性两条路径互校为准。
#include "fns/crypto/sha512.h"

#include <algorithm>
#include <cstring>

namespace fns::crypto {
namespace {

constexpr std::size_t kBlockSize = 128;

constexpr std::array<std::uint64_t, 80> kRoundConstants = {
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc,
    0x3956c25bf348b538, 0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118,
    0xd807aa98a3030242, 0x12835b0145706fbe, 0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2,
    0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235, 0xc19bf174cf692694,
    0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5,
    0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4,
    0xc6e00bf33da88fc2, 0xd5a79147930aa725, 0x06ca6351e003826f, 0x142929670a0e6e70,
    0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed, 0x53380d139d95b3df,
    0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30,
    0xd192e819d6ef5218, 0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8,
    0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8,
    0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3,
    0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b,
    0xca273eceea26619c, 0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178,
    0x06f067aa72176fba, 0x0a637dc5a2c898a6, 0x113f9804bef90dae, 0x1b710b35131c471b,
    0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc, 0x431d67c49c100d4c,
    0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817,
};

constexpr std::array<std::uint64_t, 8> kInitialHashValues = {
    0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
    0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179,
};

constexpr std::uint64_t rotr(std::uint64_t x, unsigned bits) {
    return (x >> bits) | (x << (64 - bits));
}

std::uint64_t load_be64(std::span<const std::byte> bytes) {
    std::uint64_t value = 0;
    for (const auto byte : bytes) {
        value = (value << 8) | static_cast<std::uint64_t>(static_cast<unsigned char>(byte));
    }
    return value;
}

void store_be64(std::span<std::byte, 8> out, std::uint64_t value) {
    for (int i = 7; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = static_cast<std::byte>(static_cast<unsigned char>(value & 0xFF));
        value >>= 8;
    }
}

}  // namespace

void Sha512::reset() {
    state_ = kInitialHashValues;
    buffer_.fill(std::byte{0});
    bytes_ = 0;
    buffered_ = 0;
}

void Sha512::compress(std::span<const std::byte, kBlockSize> block) {
    std::array<std::uint64_t, 80> w{};
    for (std::size_t i = 0; i < 16; ++i) {
        w[i] = load_be64(block.subspan(i * 8, 8));
    }
    for (std::size_t t = 16; t < 80; ++t) {
        const std::uint64_t s0 = rotr(w[t - 15], 1) ^ rotr(w[t - 15], 8) ^ (w[t - 15] >> 7);
        const std::uint64_t s1 = rotr(w[t - 2], 19) ^ rotr(w[t - 2], 61) ^ (w[t - 2] >> 6);
        w[t] = w[t - 16] + s0 + w[t - 7] + s1;
    }
    std::array<std::uint64_t, 8> a = state_;
    for (std::size_t t = 0; t < 80; ++t) {
        const std::uint64_t A = a[0];
        const std::uint64_t B = a[1];
        const std::uint64_t C = a[2];
        const std::uint64_t D = a[3];
        const std::uint64_t E = a[4];
        const std::uint64_t F = a[5];
        const std::uint64_t G = a[6];
        const std::uint64_t H = a[7];
        const std::uint64_t S1 = rotr(E, 14) ^ rotr(E, 18) ^ rotr(E, 41);
        const std::uint64_t ch = (E & F) ^ (~E & G);
        const std::uint64_t temp1 = H + S1 + ch + kRoundConstants[t] + w[t];
        const std::uint64_t S0 = rotr(A, 28) ^ rotr(A, 34) ^ rotr(A, 39);
        const std::uint64_t maj = (A & B) ^ (A & C) ^ (B & C);
        const std::uint64_t temp2 = S0 + maj;
        a[7] = G;
        a[6] = F;
        a[5] = E;
        a[4] = D + temp1;
        a[3] = C;
        a[2] = B;
        a[1] = A;
        a[0] = temp1 + temp2;
    }
    for (std::size_t i = 0; i < 8; ++i) {
        state_[i] += a[i];
    }
}

void Sha512::update(std::span<const std::byte> data) {
    bytes_ += static_cast<std::uint64_t>(data.size());
    while (!data.empty()) {
        if (buffered_ == kBlockSize) {
            compress(std::span<const std::byte, kBlockSize>(buffer_));
            buffer_.fill(std::byte{0});
            buffered_ = 0;
        }
        const std::size_t take = std::min(kBlockSize - buffered_, data.size());
        std::memcpy(buffer_.data() + buffered_, data.data(), take);
        buffered_ += take;
        data = data.subspan(take);
    }
}

std::array<std::byte, kSha512DigestSize> Sha512::finish() {
    // 填充：0x80、若干 0x00、末尾 128 位比特长度。长度跨两个块时补整块再写长度。
    const std::uint64_t bit_hi = bytes_ >> 61;
    const std::uint64_t bit_lo = bytes_ << 3;
    const std::byte pad_byte{0x80};
    update(std::span<const std::byte, 1>(&pad_byte, 1));
    const std::size_t pad_len = (buffered_ <= 112) ? (112 - buffered_) : (240 - buffered_);
    const std::array<std::byte, 128> zeros{};
    update(std::span<const std::byte>(zeros.data(), pad_len));
    std::array<std::byte, 16> length{};
    store_be64(std::span<std::byte, 8>(length.data(), 8), bit_hi);
    store_be64(std::span<std::byte, 8>(length.data() + 8, 8), bit_lo);
    update(std::span<const std::byte, 16>(length.data(), 16));
    // 此时 buffered_ 必为整数个块，且最后一个块已在 update 内被压入（长度填满 128 字节）。
    // 注意 update 采用「满块在下次写入时压」的策略，这里显式压掉残留的最后一块。
    if (buffered_ == kBlockSize) {
        compress(std::span<const std::byte, kBlockSize>(buffer_));
        buffer_.fill(std::byte{0});
        buffered_ = 0;
    }

    std::array<std::byte, kSha512DigestSize> out{};
    for (std::size_t i = 0; i < 8; ++i) {
        store_be64(std::span<std::byte, 8>(out.data() + i * 8, 8), state_[i]);
    }
    return out;
}

std::array<std::byte, kSha512DigestSize> sha512(std::span<const std::byte> data) {
    Sha512 hasher;
    hasher.update(data);
    return hasher.finish();
}

}  // namespace fns::crypto
