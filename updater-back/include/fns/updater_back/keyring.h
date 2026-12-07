#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/updater_back/error.h"

namespace fns::updater_back {

struct SignedEnvelope;

// 密钥用途：清单签名与应用内 appcast 签名彼此独立，互不授权。
enum class KeyPurpose {
    Manifest,
    Appcast,
};

// 一把已登记的公钥；key_id 用于在 keyring 中定位，public_key_hex 为 64 个十六进制字符。
struct SigningKey {
    std::string key_id;
    KeyPurpose purpose = KeyPurpose::Manifest;
    std::string public_key_hex;
};

// 多密钥集合：按「用途 + key_id」选钥，不同用途各自独立验签。
// 空 keyring 表示不启用多钥，Updater 回退到 UpdateConfig::public_key_hex。
class Keyring {
   public:
    void add(SigningKey key);

    bool empty() const noexcept { return keys_.empty(); }
    std::size_t size() const noexcept { return keys_.size(); }

    // 选择公钥：
    // - key_id 非空：精确匹配用途与 key_id，缺失返回 KeyNotFound；
    // - key_id 为空：该用途下必须恰好一把密钥，否则 KeyNotFound / KeyAmbiguous。
    std::expected<SigningKey, UpdateError> select(KeyPurpose purpose,
                                                  std::string_view key_id = {}) const;

    // 选钥并校验签名；公钥十六进制非法返回 InvalidKey，验签失败返回 false。
    std::expected<bool, UpdateError> verify(KeyPurpose purpose, std::string_view key_id,
                                            std::span<const std::byte> message,
                                            std::span<const std::byte> signature) const;

   private:
    std::vector<SigningKey> keys_;
};

// 用 keyring 指定用途的密钥校验外层信封（base64 解码后验签）。
std::expected<bool, UpdateError> verify_envelope(const Keyring& keyring, KeyPurpose purpose,
                                                 const SignedEnvelope& envelope);

}  // namespace fns::updater_back
