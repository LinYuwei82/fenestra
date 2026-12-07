#include "fns/updater/keyring.h"

#include <utility>
#include <vector>

#include "fns/crypto/signature.h"

namespace fns::updater {
namespace {

bool is_hex_digit(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

}  // namespace

std::expected<void, UpdateError> Keyring::add(SigningKey key) {
    if (key.public_key_hex.size() != 64) {
        return std::unexpected(UpdateError::InvalidKey);
    }
    for (const char c : key.public_key_hex) {
        if (!is_hex_digit(c)) {
            return std::unexpected(UpdateError::InvalidKey);
        }
    }
    for (const auto& existing : keys_) {
        // 同一用途下 key_id 重复＝选择结果不唯一，登记时就拒掉。
        if (existing.purpose == key.purpose && existing.key_id == key.key_id) {
            return std::unexpected(UpdateError::InvalidKey);
        }
    }
    keys_.push_back(std::move(key));
    return {};
}

std::expected<SigningKey, UpdateError> Keyring::select(KeyPurpose purpose,
                                                      std::string_view key_id) const {
    if (!key_id.empty()) {
        for (const auto& key : keys_) {
            if (key.purpose == purpose && key.key_id == key_id) {
                return key;
            }
        }
        return std::unexpected(UpdateError::KeyNotFound);
    }
    const SigningKey* match = nullptr;
    for (const auto& key : keys_) {
        if (key.purpose != purpose) {
            continue;
        }
        if (match != nullptr) {
            return std::unexpected(UpdateError::KeyAmbiguous);
        }
        match = &key;
    }
    if (match == nullptr) {
        return std::unexpected(UpdateError::KeyNotFound);
    }
    return *match;
}

std::expected<bool, UpdateError> Keyring::verify(KeyPurpose purpose, std::string_view key_id,
                                                 std::span<const std::byte> message,
                                                 std::span<const std::byte> signature) const {
    auto key = select(purpose, key_id);
    if (!key) {
        return std::unexpected(key.error());
    }
    auto public_key = crypto::decode_hex(key->public_key_hex);
    if (!public_key) {
        return std::unexpected(UpdateError::InvalidKey);
    }
    auto result = crypto::verify_ed25519(message, signature,
                                         std::span<const std::byte>(*public_key));
    if (!result) {
        return std::unexpected(from_crypto_error(result.error()));
    }
    return *result;
}

std::expected<bool, UpdateError> verify_envelope(const Keyring& keyring, KeyPurpose purpose,
                                                const DecodedEnvelope& envelope) {
    return keyring.verify(purpose, envelope.key_id, envelope.payload, envelope.signature);
}

}  // namespace fns::updater
