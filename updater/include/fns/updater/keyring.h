#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/manifest.h"

namespace fns::updater {

// 密钥用途：清单签名与 appcast 签名彼此独立，互不授权——用 Appcast 钥签出的清单必须验不过。
enum class KeyPurpose {
    Manifest,
    Appcast,
};

constexpr std::string_view to_string(KeyPurpose purpose) noexcept {
    return purpose == KeyPurpose::Appcast ? "appcast" : "manifest";
}

// 一把已登记的公钥；public_key_hex 为 64 个十六进制字符（Ed25519 32 字节）。
struct SigningKey {
    std::string key_id;
    KeyPurpose purpose = KeyPurpose::Manifest;
    std::string public_key_hex;
};

// 多密钥集合：按「用途 ＋ key_id」选钥。首轮没有「空 keyring 时回退到单一公钥」这条旧路：
// 未登记任何密钥就是不可用（KeyNotFound），而不是拿调用方另传的裸公钥兜底。
class Keyring {
   public:
    // 登记即校验：hex 长度或字符非法＝InvalidKey，不把坏钥留到验签时才炸。
    std::expected<void, UpdateError> add(SigningKey key);

    bool empty() const noexcept { return keys_.empty(); }
    std::size_t size() const noexcept { return keys_.size(); }

    // key_id 非空：精确匹配用途＋key_id，缺失＝KeyNotFound。
    // key_id 为空：该用途下必须恰好一把，否则 KeyNotFound（0 把）／KeyAmbiguous（多把）。
    std::expected<SigningKey, UpdateError> select(KeyPurpose purpose,
                                                 std::string_view key_id = {}) const;

    // 选钥＋验签。公钥本身非法＝InvalidKey；签名不匹配返回 false（由调用方定错误码）。
    std::expected<bool, UpdateError> verify(KeyPurpose purpose, std::string_view key_id,
                                            std::span<const std::byte> message,
                                            std::span<const std::byte> signature) const;

   private:
    std::vector<SigningKey> keys_;
};

// 用指定用途的密钥校验已解码信封（对 payload 原始字节验签，绝不对 base64 文本验签）。
std::expected<bool, UpdateError> verify_envelope(const Keyring& keyring, KeyPurpose purpose,
                                                 const DecodedEnvelope& envelope);

}  // fns::updater
