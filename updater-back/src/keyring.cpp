#include "fns/updater_back/keyring.h"

#include <utility>

#include "base64.h"
#include "fns/updater_back/manifest.h"
#include "fns/crypto/signature.h"

namespace fns::updater_back {

void Keyring::add(SigningKey key) { keys_.push_back(std::move(key)); }

std::expected<SigningKey, UpdateError> Keyring::select(KeyPurpose purpose,
                                                       std::string_view key_id) const {
    if (!key_id.empty()) {
        for (const SigningKey& key : keys_) {
            if (key.purpose == purpose && key.key_id == key_id) {
                return key;
            }
        }
        return std::unexpected(UpdateError::KeyNotFound);
    }

    // key_id 缺省：仅当该用途下恰好一把密钥时才可无歧义选择。
    const SigningKey* found = nullptr;
    std::size_t matches = 0;
    for (const SigningKey& key : keys_) {
        if (key.purpose != purpose) {
            continue;
        }
        ++matches;
        found = &key;
    }
    if (matches == 0) {
        return std::unexpected(UpdateError::KeyNotFound);
    }
    if (matches > 1) {
        return std::unexpected(UpdateError::KeyAmbiguous);
    }
    return *found;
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
    auto result = crypto::verify_ed25519(message, signature, *public_key);
    if (!result) {
        return std::unexpected(from_crypto_error(result.error()));
    }
    return *result;
}

std::expected<bool, UpdateError> verify_envelope(const Keyring& keyring, KeyPurpose purpose,
                                                 const SignedEnvelope& envelope) {
    auto payload = base64_decode(envelope.payload_b64);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    auto signature = base64_decode(envelope.signature_b64);
    if (!signature) {
        return std::unexpected(signature.error());
    }
    return keyring.verify(purpose, envelope.key_id, *payload, *signature);
}

}  // namespace fns::updater_back
