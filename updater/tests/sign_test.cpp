// Ed25519 签名/验签回归：使用 RFC 8032 测试向量校验 TweetNaCl 私钥约定。
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/signature.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

std::span<const std::byte> as_bytes(std::string_view text) {
    return {reinterpret_cast<const std::byte*>(text.data()), text.size()};
}

}  // namespace

int main() {
    using fns::updater::decode_hex;
    using fns::updater::encode_hex;
    using fns::updater::sign_ed25519;
    using fns::updater::verify_ed25519;

    // RFC 8032 §7.1 第 1 组：私钥 seed || public_key 与空消息签名。
    const auto secret = decode_hex(
        "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const auto public_key = decode_hex(
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    CHECK(secret.has_value());
    CHECK(public_key.has_value());
    if (!secret || !public_key) {
        return 1;
    }

    const auto signature = sign_ed25519({}, std::span<const std::byte>(*secret));
    CHECK(signature.has_value());
    if (!signature) {
        std::fprintf(stderr, "signing failed: %s\n",
                     std::string(fns::updater::to_string(signature.error())).c_str());
        return 1;
    }
    CHECK(encode_hex(*signature) ==
          "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
          "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");

    // 自签自验：非空消息往返一致。
    const auto message = as_bytes("fenestra release");
    const auto signed_msg = sign_ed25519(message, std::span<const std::byte>(*secret));
    CHECK(signed_msg.has_value());
    if (signed_msg) {
        const auto ok = verify_ed25519(message, std::span<const std::byte>(*signed_msg),
                                       std::span<const std::byte>(*public_key));
        CHECK(ok.has_value() && *ok);
        const auto tampered = verify_ed25519(as_bytes("fenestra release!"),
                                             std::span<const std::byte>(*signed_msg),
                                             std::span<const std::byte>(*public_key));
        CHECK(tampered.has_value() && !*tampered);
    }

    // 私钥长度非法时明确报 InvalidKey。
    const auto bad = sign_ed25519(message, as_bytes("short"));
    CHECK(!bad.has_value());
    CHECK(!bad.has_value() && bad.error() == fns::updater::UpdateError::InvalidKey);

    std::printf("sign_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
