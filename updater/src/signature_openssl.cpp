#include "fns/updater/signature.h"

#include <memory>

#include <openssl/evp.h>

namespace fns::updater {
namespace {

struct PkeyDeleter {
    void operator()(EVP_PKEY* key) const noexcept { EVP_PKEY_free(key); }
};

struct CtxDeleter {
    void operator()(EVP_MD_CTX* ctx) const noexcept { EVP_MD_CTX_free(ctx); }
};

using PkeyPtr = std::unique_ptr<EVP_PKEY, PkeyDeleter>;
using CtxPtr = std::unique_ptr<EVP_MD_CTX, CtxDeleter>;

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

    PkeyPtr key(EVP_PKEY_new_raw_public_key(
        EVP_PKEY_ED25519, nullptr,
        reinterpret_cast<const unsigned char*>(public_key.data()), public_key.size()));
    if (!key) {
        return std::unexpected(UpdateError::CryptoUnavailable);
    }

    CtxPtr ctx(EVP_MD_CTX_new());
    if (!ctx) {
        return std::unexpected(UpdateError::CryptoUnavailable);
    }

    // Ed25519 为纯签名算法，摘要参数传 nullptr。
    if (EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) != 1) {
        return std::unexpected(UpdateError::CryptoUnavailable);
    }

    const int result = EVP_DigestVerify(
        ctx.get(), reinterpret_cast<const unsigned char*>(signature.data()), signature.size(),
        reinterpret_cast<const unsigned char*>(message.data()), message.size());

    if (result == 1) {
        return true;
    }
    if (result == 0) {
        return false;
    }
    return std::unexpected(UpdateError::CryptoUnavailable);
}

}  // namespace fns::updater
