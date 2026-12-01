#include "fns/updater/signature.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// TweetNaCl 的 tweetnacl.h 把 crypto_sign_open 宏映射为具体实现名；
// 以 C 方式编译后真正导出的符号是 crypto_sign_ed25519_tweet_open。
#define crypto_sign_open crypto_sign_ed25519_tweet_open
extern "C" int crypto_sign_open(unsigned char* m, unsigned long long* mlen,
                                const unsigned char* sm, unsigned long long n,
                                const unsigned char* pk);

// 签名入口同样导出为固定符号；签名结果为 sm = signature(64) || message。
extern "C" int crypto_sign_ed25519_tweet(unsigned char* sm, unsigned long long* smlen,
                                         const unsigned char* m, unsigned long long n,
                                         const unsigned char* sk);

namespace fns::updater {
namespace {

bool is_hex_digit(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

std::uint8_t hex_value(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return static_cast<std::uint8_t>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<std::uint8_t>(c - 'a' + 10);
    }
    return static_cast<std::uint8_t>(c - 'A' + 10);
}

}  // namespace

std::string encode_hex(std::span<const std::byte> bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const std::byte byte : bytes) {
        const auto value = static_cast<std::uint8_t>(byte);
        out.push_back(kHex[value >> 4]);
        out.push_back(kHex[value & 0x0F]);
    }
    return out;
}

std::optional<std::vector<std::byte>> decode_hex(std::string_view hex) {
    if (hex.size() % 2 != 0) {
        return std::nullopt;
    }
    std::vector<std::byte> out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        if (!is_hex_digit(hex[i]) || !is_hex_digit(hex[i + 1])) {
            return std::nullopt;
        }
        const auto high = static_cast<std::uint8_t>(hex_value(hex[i]) << 4);
        const auto low = hex_value(hex[i + 1]);
        out.push_back(static_cast<std::byte>(high | low));
    }
    return out;
}

std::expected<bool, UpdateError> verify_ed25519(std::span<const std::byte> message,
                                                std::span<const std::byte> signature,
                                                std::span<const std::byte> public_key) {
    // Ed25519 公钥固定 32 字节、签名固定 64 字节，长度不符直接判为无效签名。
    if (public_key.size() != 32 || signature.size() != 64) {
        return false;
    }

    // TweetNaCl 要求输入为连续的“签名 || 消息”缓冲区。
    std::vector<unsigned char> sm;
    sm.reserve(signature.size() + message.size());
    const auto* sig_begin = reinterpret_cast<const unsigned char*>(signature.data());
    sm.insert(sm.end(), sig_begin, sig_begin + signature.size());
    if (!message.empty()) {
        const auto* msg_begin = reinterpret_cast<const unsigned char*>(message.data());
        sm.insert(sm.end(), msg_begin, msg_begin + message.size());
    }

    // TweetNaCl 会先把整个 sm 复制进输出缓冲区，因此输出容量必须是 sm.size()（64 + 消息长度），
    // 不能只按消息长度分配，否则会越界写入。
    std::vector<unsigned char> opened(sm.size());
    unsigned long long opened_len = 0;
    const int rc = crypto_sign_open(opened.data(), &opened_len, sm.data(),
                                    static_cast<unsigned long long>(sm.size()),
                                    reinterpret_cast<const unsigned char*>(public_key.data()));

    if (rc == 0) {
        return true;
    }
    if (rc == -1) {
        return false;
    }
    return std::unexpected(UpdateError::CryptoUnavailable);
}

std::expected<std::vector<std::byte>, UpdateError> sign_ed25519(
    std::span<const std::byte> message, std::span<const std::byte> secret_key) {
    // TweetNaCl 约定私钥为 seed(32) || public_key(32)。
    if (secret_key.size() != 64) {
        return std::unexpected(UpdateError::InvalidKey);
    }

    // crypto_sign 输出“签名 || 消息”，容量需为 64 + 消息长度。
    std::vector<unsigned char> sm(message.size() + 64);
    unsigned long long sm_len = 0;
    const int rc = crypto_sign_ed25519_tweet(
        sm.data(), &sm_len, reinterpret_cast<const unsigned char*>(message.data()),
        static_cast<unsigned long long>(message.size()),
        reinterpret_cast<const unsigned char*>(secret_key.data()));
    if (rc != 0) {
        return std::unexpected(UpdateError::CryptoUnavailable);
    }

    // Ed25519 的分离签名即 sm 的前 64 字节。
    std::vector<std::byte> signature(64);
    std::memcpy(signature.data(), sm.data(), signature.size());
    return signature;
}

}  // namespace fns::updater
