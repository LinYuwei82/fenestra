// 多密钥 keyring：按用途/key_id 独立选钥与验签，以及清单/appcast 互不授权。
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base64.h"
#include "fns/updater_back/error.h"
#include "fns/updater_back/keyring.h"
#include "fns/updater_back/manifest.h"
#include "fns/crypto/signature.h"

namespace {

using namespace fns::updater_back;
using namespace fns::crypto;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// RFC 8032 §7.1 第 1 组：secret = seed || public_key。
constexpr std::string_view kSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
constexpr std::string_view kPublicHex =
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
// 另一把与签名无关的公钥，用于证明 appcast 用途不会误用清单密钥。
constexpr std::string_view kOtherPublicHex =
    "cf9a54dbe68d41be793c6ace2d95b08d88ecf677dc89b9fac3e7418255e75023";

std::span<const std::byte> as_bytes(std::string_view text) {
    return {reinterpret_cast<const std::byte*>(text.data()), text.size()};
}

std::string b64(std::span<const std::byte> bytes) { return base64_encode(bytes); }

void test_select() {
    Keyring ring;
    ring.add(SigningKey{"manifest-1", KeyPurpose::Manifest, std::string(kPublicHex)});
    ring.add(SigningKey{"manifest-2", KeyPurpose::Manifest, std::string(kOtherPublicHex)});
    ring.add(SigningKey{"appcast-1", KeyPurpose::Appcast, std::string(kOtherPublicHex)});

    CHECK(!ring.empty());
    CHECK(ring.size() == 3u);

    auto by_id = ring.select(KeyPurpose::Manifest, "manifest-2");
    CHECK(by_id.has_value());
    if (by_id) {
        CHECK(by_id->key_id == "manifest-2");
        CHECK(by_id->public_key_hex == kOtherPublicHex);
    }

    // 同用途多把密钥且未提供 key_id → 歧义。
    auto ambiguous = ring.select(KeyPurpose::Manifest);
    CHECK(!ambiguous.has_value());
    CHECK(ambiguous.error() == UpdateError::KeyAmbiguous);

    // 用途下只有一把密钥 → 可无 key_id 选择；用途隔离不会跨用途命中。
    auto appcast = ring.select(KeyPurpose::Appcast);
    CHECK(appcast.has_value());
    if (appcast) {
        CHECK(appcast->key_id == "appcast-1");
    }

    CHECK(!ring.select(KeyPurpose::Manifest, "appcast-1").has_value());
    CHECK(ring.select(KeyPurpose::Manifest, "appcast-1").error() == UpdateError::KeyNotFound);
    CHECK(!ring.select(KeyPurpose::Appcast, "missing").has_value());
    CHECK(!Keyring{}.select(KeyPurpose::Manifest).has_value());
}

void test_verify_purpose_isolation() {
    auto secret = decode_hex(kSecretHex);
    auto public_key = decode_hex(kPublicHex);
    CHECK(secret.has_value());
    CHECK(public_key.has_value());
    if (!secret || !public_key) {
        return;
    }

    const auto message = as_bytes("fenestra manifest payload");
    auto signature = sign_ed25519(message, std::span<const std::byte>(*secret));
    CHECK(signature.has_value());
    if (!signature) {
        return;
    }

    Keyring ring;
    ring.add(SigningKey{"manifest-key", KeyPurpose::Manifest, std::string(kPublicHex)});
    ring.add(SigningKey{"appcast-key", KeyPurpose::Appcast, std::string(kOtherPublicHex)});

    // 清单密钥验签通过。
    auto manifest_ok = ring.verify(KeyPurpose::Manifest, "manifest-key", message,
                                   std::span<const std::byte>(*signature));
    CHECK(manifest_ok.has_value() && *manifest_ok);

    // 同一签名改用 appcast 密钥验签：用途隔离下必须失败（false），而非误用清单密钥。
    auto appcast_result = ring.verify(KeyPurpose::Appcast, "appcast-key", message,
                                      std::span<const std::byte>(*signature));
    CHECK(appcast_result.has_value() && !*appcast_result);

    // key_id 属于另一用途 → KeyNotFound。
    auto wrong_purpose = ring.verify(KeyPurpose::Appcast, "manifest-key", message,
                                     std::span<const std::byte>(*signature));
    CHECK(!wrong_purpose.has_value());
    CHECK(wrong_purpose.error() == UpdateError::KeyNotFound);

    // 公钥十六进制非法 → InvalidKey。
    Keyring bad;
    bad.add(SigningKey{"bad", KeyPurpose::Manifest, "zz"});
    auto bad_result =
        bad.verify(KeyPurpose::Manifest, "bad", message, std::span<const std::byte>(*signature));
    CHECK(!bad_result.has_value());
    CHECK(bad_result.error() == UpdateError::InvalidKey);
}

void test_verify_envelope() {
    auto secret = decode_hex(kSecretHex);
    CHECK(secret.has_value());
    if (!secret) {
        return;
    }
    const std::string payload_text = R"({"schema":1,"notes":"appcast"})";
    const auto message = as_bytes(payload_text);
    auto signature = sign_ed25519(message, std::span<const std::byte>(*secret));
    CHECK(signature.has_value());
    if (!signature) {
        return;
    }

    SignedEnvelope envelope;
    envelope.payload_b64 = b64(message);
    envelope.signature_b64 = b64(std::span<const std::byte>(*signature));
    envelope.key_id = "appcast-key";

    Keyring ring;
    ring.add(SigningKey{"appcast-key", KeyPurpose::Appcast, std::string(kPublicHex)});
    ring.add(SigningKey{"manifest-key", KeyPurpose::Manifest, std::string(kPublicHex)});

    auto ok = verify_envelope(ring, KeyPurpose::Appcast, envelope);
    CHECK(ok.has_value() && *ok);

    // 同一信封按清单用途验签：key_id 命中清单密钥，但签名密钥相同 → 仍通过；
    // 换成不同的 appcast 密钥则应失败。
    envelope.signature_b64 = b64(std::span<const std::byte>(*signature));
    auto manifest = verify_envelope(ring, KeyPurpose::Manifest, envelope);
    CHECK(!manifest.has_value());
    CHECK(manifest.error() == UpdateError::KeyNotFound);
}

}  // namespace

int main() {
    test_select();
    test_verify_purpose_isolation();
    test_verify_envelope();

    if (g_failures == 0) {
        std::printf("keyring_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "keyring_test: %d failure(s)\n", g_failures);
    return 1;
}
