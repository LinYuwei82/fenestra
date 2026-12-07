// v2 keyring 回归：登记即校验、按「用途＋key_id」选钥、用途彼此独立互不授权。
// 信任根第③条（KeyPurpose+key_id 隔离）在此钉住：Appcast 用途的密钥不得签清单。
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include "base64.h"
#include "fns/crypto/signature.h"
#include "fns/updater/error.h"
#include "fns/updater/keyring.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::updater::Keyring;
using fns::updater::KeyPurpose;
using fns::updater::SigningKey;
using fns::updater::UpdateError;

constexpr std::string_view kSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
constexpr std::string_view kOtherSecretHex =
    "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"
    "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c";

std::string public_hex_of(std::string_view secret_hex) {
    auto secret = fns::crypto::decode_hex(secret_hex);
    if (!secret) {
        ++g_failures;
        return {};
    }
    return fns::crypto::encode_hex(std::span<const std::byte>(*secret).subspan(32, 32));
}

std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out;
    out.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        out[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return out;
}

std::vector<std::byte> signature_of(std::string_view secret_hex, std::string_view message) {
    const auto secret = fns::crypto::decode_hex(secret_hex);
    const auto payload = bytes_of(message);
    auto signature = fns::crypto::sign_ed25519(std::span<const std::byte>(payload),
                                               std::span<const std::byte>(*secret));
    if (!signature) {
        ++g_failures;
        return {};
    }
    return *signature;
}

SigningKey key(std::string_view key_id, KeyPurpose purpose, std::string_view secret_hex) {
    SigningKey entry;
    entry.key_id = std::string(key_id);
    entry.purpose = purpose;
    entry.public_key_hex = public_hex_of(secret_hex);
    return entry;
}

void expect_select_error(const Keyring& ring, KeyPurpose purpose, std::string_view key_id,
                         UpdateError want) {
    auto result = ring.select(purpose, key_id);
    // 成功态下不得读 error()（std::expected 的 error() 仅在失败态有效），故先算文案。
    const std::string got =
        result.has_value() ? std::string("<value>")
                           : std::string(fns::updater::to_string(result.error()));
    if (result.has_value() || result.error() != want) {
        std::fprintf(stderr, "FAIL select(%s,%s): 期望 %s，实际 %s\n",
                     std::string(fns::updater::to_string(purpose)).c_str(),
                     std::string(key_id).c_str(),
                     std::string(fns::updater::to_string(want)).c_str(), got.c_str());
        ++g_failures;
    }
}

}  // namespace

int main() {
    const std::string manifest_public = public_hex_of(kSecretHex);
    const std::string other_public = public_hex_of(kOtherSecretHex);

    // 1) 登记即校验：长度／字符／同用途重复 key_id。
    {
        Keyring ring;
        CHECK(ring.add(key("k1", KeyPurpose::Manifest, kSecretHex)).has_value());
        CHECK(ring.size() == 1);

        SigningKey short_key;
        short_key.key_id = "bad";
        short_key.public_key_hex = manifest_public.substr(0, 62);
        CHECK(!ring.add(short_key).has_value());

        SigningKey odd_key;
        odd_key.key_id = "odd";
        odd_key.public_key_hex = std::string(64, 'g');
        CHECK(!ring.add(odd_key).has_value());

        CHECK(!ring.add(key("k1", KeyPurpose::Manifest, kOtherSecretHex)).has_value());
        // 同 key_id 不同用途＝两条独立通道，允许并存。
        CHECK(ring.add(key("k1", KeyPurpose::Appcast, kOtherSecretHex)).has_value());
        CHECK(ring.size() == 2);
        CHECK(!ring.empty());
    }

    // 2) 选钥矩阵。
    {
        Keyring ring;
        CHECK(ring.add(key("m1", KeyPurpose::Manifest, kSecretHex)).has_value());
        CHECK(ring.add(key("a1", KeyPurpose::Appcast, kOtherSecretHex)).has_value());

        auto picked = ring.select(KeyPurpose::Manifest, "m1");
        CHECK(picked && picked->public_key_hex == manifest_public);

        expect_select_error(ring, KeyPurpose::Manifest, "a1", UpdateError::KeyNotFound);
        expect_select_error(ring, KeyPurpose::Appcast, "m1", UpdateError::KeyNotFound);
        expect_select_error(ring, KeyPurpose::Manifest, "nope", UpdateError::KeyNotFound);

        // 缺 key_id：该用途下恰好一把 → 命中；两把 → KeyAmbiguous；零把 → KeyNotFound。
        CHECK(ring.select(KeyPurpose::Manifest).has_value());
        CHECK(ring.select(KeyPurpose::Manifest)->key_id == "m1");
        Keyring single;
        CHECK(single.add(key("m1", KeyPurpose::Manifest, kSecretHex)).has_value());
        // 该用途下恰好一把：缺 key_id 也能命中。
        CHECK(single.select(KeyPurpose::Manifest).has_value());
        Keyring empty;
        expect_select_error(empty, KeyPurpose::Manifest, "", UpdateError::KeyNotFound);
        Keyring two;
        CHECK(two.add(key("m1", KeyPurpose::Manifest, kSecretHex)).has_value());
        CHECK(two.add(key("m2", KeyPurpose::Manifest, kOtherSecretHex)).has_value());
        expect_select_error(two, KeyPurpose::Manifest, "", UpdateError::KeyAmbiguous);
        // 歧义只影响缺 key_id 的路径：点名 key_id 仍能精确命中。
        CHECK(two.select(KeyPurpose::Manifest, "m2").has_value());
    }

    // 3) 验签：正向通过、篡改失败、错钥失败、跨用途失败。
    {
        Keyring ring;
        CHECK(ring.add(key("m1", KeyPurpose::Manifest, kSecretHex)).has_value());
        CHECK(ring.add(key("a1", KeyPurpose::Appcast, kOtherSecretHex)).has_value());
        const std::string message = "{\"schema\":2,\"release_seq\":42}";
        const auto payload = bytes_of(message);
        const auto good = signature_of(kSecretHex, message);
        const auto wrong = signature_of(kOtherSecretHex, message);

        auto verified = ring.verify(KeyPurpose::Manifest, "m1", payload, good);
        CHECK(verified.has_value() && *verified);
        auto rejected = ring.verify(KeyPurpose::Manifest, "m1", payload, wrong);
        CHECK(rejected.has_value() && !*rejected);  // false＝签名不匹配，由调用方定错误码

        // 同一把公钥不能既当清单钥又当 appcast 钥用（用途隔离）。
        expect_select_error(ring, KeyPurpose::Manifest, "a1", UpdateError::KeyNotFound);
        auto crossed = ring.verify(KeyPurpose::Manifest, "a1", payload, wrong);
        CHECK(!crossed.has_value());

        // 篡改一个字节即验不过。
        auto tampered = payload;
        tampered[5] = static_cast<std::byte>(static_cast<unsigned char>(tampered[5]) ^ 0x01);
        auto tampered_result = ring.verify(KeyPurpose::Manifest, "m1", tampered, good);
        CHECK(tampered_result.has_value() && !*tampered_result);

        // 签名长度非法（非 64 字节）判为不匹配，不是崩溃也不是「通过」。
        const std::vector<std::byte> short_sig(good.begin(), good.begin() + 32);
        auto short_result = ring.verify(KeyPurpose::Manifest, "m1", payload, short_sig);
        CHECK(short_result.has_value() && !*short_result);
    }

    // 4) 信封校验走 payload 原始字节（不是 base64 文本）。
    {
        Keyring ring;
        CHECK(ring.add(key("m1", KeyPurpose::Manifest, kSecretHex)).has_value());
        const std::string message = "{\"schema\":2}";
        fns::updater::DecodedEnvelope envelope;
        envelope.payload = bytes_of(message);
        envelope.signature = signature_of(kSecretHex, message);
        envelope.key_id = "m1";
        envelope.payload_text = message;
        auto ok = fns::updater::verify_envelope(ring, KeyPurpose::Manifest, envelope);
        CHECK(ok.has_value() && *ok);

        // 对 base64 文本签名（常见误实现）必须验不过。
        const std::string encoded = fns::updater::base64_encode(std::span<const std::byte>(envelope.payload));
        envelope.signature = signature_of(kSecretHex, encoded);
        auto bad = fns::updater::verify_envelope(ring, KeyPurpose::Manifest, envelope);
        CHECK(bad.has_value() && !*bad);
    }

    std::printf("keyring_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
