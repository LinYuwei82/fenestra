#pragma once
// 更新器信任根用例的公共桩：RFC 8032 测试密钥、信封构造／篡改、计数 profile、游标读写。
// trust（HTTP 取清单）与 feed（注入源取清单）两个 TU 走的是同一条链路，只有来源不同，
// 故桩只写一次——「注入源不绕过验签」这条断言必须和真取路径共用同一套构造器才有意义。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/crypto/signature.h"
#include "fns/updater/error.h"
#include "fns/updater/http.h"
#include "fns/updater/keyring.h"
#include "fns/updater/manifest.h"
#include "fns/updater/state.h"
#include "fns/updater/updater.h"

extern int g_failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

#define CHECK_ERR(expr, want, label)                                                     \
    do {                                                                                 \
        const auto outcome = (expr);                                                     \
        /* 成功态下不读 error()：std::expected 的 error() 仅失败态有效。 */                    \
        const std::string got =                                                          \
            outcome.has_value() ? std::string("<value>")                                 \
                                : std::string(fns::updater::to_string(outcome.error())); \
        if (!outcome.has_value() && outcome.error() == (want)) {                         \
            break;                                                                       \
        }                                                                                \
        std::fprintf(stderr, "FAIL %s: 期望 %s，实际 %s\n", std::string(label).c_str(),  \
                     std::string(fns::updater::to_string(want)).c_str(), got.c_str());   \
        ++g_failures;                                                                    \
    } while (false)

namespace fns_updater_test {

using fns::updater::CursorKey;
using fns::updater::HttpClient;
using fns::updater::HttpResponse;
using fns::updater::Keyring;
using fns::updater::KeyPurpose;
using fns::updater::ManifestIdentity;
using fns::updater::ManifestProfile;
using fns::updater::ReleaseChannel;
using fns::updater::ReleaseCursor;
using fns::updater::ReleaseStateStore;
using fns::updater::SigningKey;
using fns::updater::UpdateError;
using fns::updater::UpdateInfo;
using fns::updater::UpdaterOptions;
using fns::updater::Version;

// RFC 8032 §7.1 第 1／第 2 组测试向量（seed || public_key），仅测试签名用。
inline constexpr std::string_view kSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
inline constexpr std::string_view kOtherSecretHex =
    "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"
    "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c";

inline std::vector<std::byte> secret_of(std::string_view hex) {
    auto decoded = fns::crypto::decode_hex(hex);
    return decoded.has_value() ? *decoded : std::vector<std::byte>{};
}

inline std::string public_hex_of(std::string_view secret_hex) {
    const auto secret = secret_of(secret_hex);
    return fns::crypto::encode_hex(std::span<const std::byte>(secret).subspan(32, 32));
}

inline std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out;
    out.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        out[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return out;
}

inline std::string b64(std::string_view text) {
    const auto bytes = bytes_of(text);
    return fns::updater::base64_encode(std::span<const std::byte>(bytes));
}

// 64 字节全零摘要的 base64：仅让清单形态合法，摘要真值校验在 WP-4 的下载用例里。
inline std::string fake_sha512() {
    return fns::updater::base64_encode(std::vector<std::byte>(64));
}

inline std::string payload_json(std::string_view version, std::uint64_t seq,
                                std::string_view channel = "stable",
                                std::string_view product = "demo",
                                std::string_view format = "fns-v2", int schema = 2) {
    return "{\"schema\":" + std::to_string(schema) + ",\"format\":\"" + std::string(format) +
           "\",\"product\":\"" + std::string(product) + "\",\"version\":\"" + std::string(version) +
           "\",\"release_seq\":" + std::to_string(seq) + ",\"channel\":\"" + std::string(channel) +
           "\",\"releaseNotes\":\"note " + std::string(version) +
           "\",\"files\":[{\"url\":\"https://example.test/app.exe\",\"sha512\":\"" + fake_sha512() +
           "\",\"size\":4096,\"platform\":\"windows\"}]}";
}

// v1 清单（schema 1、无 format、sha256 单包）：签名可以是真的，但本模块不认领。
inline std::string v1_payload_json() {
    return "{\"schema\":1,\"product\":\"demo\",\"version\":\"1.4.2\",\"release_seq\":7,"
           "\"url\":\"https://example.test/setup.exe\",\"sha256\":\"" +
           std::string(64, '0') + "\",\"size\":4,\"notes\":\"v1\"}";
}

// 用指定私钥对 payload 原始字节签名，产出外层信封 JSON。
inline std::string signed_body(std::string_view secret_hex, std::string_view payload,
                               std::string_view key_id = {}) {
    const auto secret = secret_of(secret_hex);
    const auto message = bytes_of(payload);
    auto signature = fns::crypto::sign_ed25519(std::span<const std::byte>(message),
                                               std::span<const std::byte>(secret));
    if (!signature) {
        std::fprintf(stderr, "FAIL: 测试签名本身失败\n");
        ++g_failures;
        return {};
    }
    std::string out = "{\"payload\":\"" + b64(payload) + "\",\"signature\":\"" +
                      fns::updater::base64_encode(std::span<const std::byte>(*signature)) + "\"";
    if (!key_id.empty()) {
        out += ",\"key_id\":\"" + std::string(key_id) + "\"";
    }
    out += "}";
    return out;
}

// 只换 payload 段、signature 原样保留＝典型「改清单内容但不重签」攻击。
inline std::string tampered(std::string_view body, std::string_view replacement) {
    const auto head = std::string_view("\"payload\":\"");
    const auto start = body.find(head);
    if (start == std::string_view::npos) {
        ++g_failures;
        return std::string(body);
    }
    const auto from = start + head.size();
    const auto to = body.find('"', from);
    return std::string(body.substr(0, from)) + b64(replacement) + std::string(body.substr(to));
}

class FakeClient final : public HttpClient {
   public:
    FakeClient(std::string body, int status = 200) : body_(std::move(body)), status_(status) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        ++requests;
        last_url = std::string(url);
        HttpResponse response;
        response.status = status_;
        response.body = body_;
        return response;
    }

    int requests = 0;
    std::string last_url;

   private:
    std::string body_;
    int status_ = 200;
};

// 计数探针：包裹真 v2 profile，用来证明「验签不过时解析根本没发生」而不是「没跑到那一步」。
class CountingProfile final : public ManifestProfile {
   public:
    CountingProfile() : inner_(fns::updater::make_v2_profile("demo")) {}

    bool supports(const ManifestIdentity& identity) const override {
        ++supports_calls;
        return inner_->supports(identity);
    }

    std::expected<UpdateInfo, UpdateError> parse(std::string_view text) const override {
        ++parse_calls;
        return inner_->parse(text);
    }

    mutable int supports_calls = 0;
    mutable int parse_calls = 0;

   private:
    std::shared_ptr<const ManifestProfile> inner_;
};

inline Keyring manifest_keyring(std::string_view key_id = "k1") {
    Keyring keyring;
    SigningKey key;
    key.key_id = std::string(key_id);
    key.purpose = KeyPurpose::Manifest;
    key.public_key_hex = public_hex_of(kSecretHex);
    const bool added = keyring.add(std::move(key)).has_value();
    if (!added) {
        ++g_failures;
    }
    return keyring;
}

inline UpdaterOptions base_options() {
    UpdaterOptions options;
    options.feed_url = "https://example.test/feed.json";
    options.product = "demo";
    options.current_version = Version{1, 4, 1};
    options.keyring = manifest_keyring();
    return options;
}

// 本模块的 v2 游标键（product ＋ format ＋ channel）。
inline CursorKey cursor_key(std::string_view channel = "stable") {
    CursorKey key;
    key.product = "demo";
    key.format = "fns-v2";
    key.channel = channel == "beta" ? ReleaseChannel::Beta : ReleaseChannel::Stable;
    return key;
}

// 预置游标（同秒序号已见过）：具名构造避开函数式宏里的花括号逗号。
inline bool seed_cursor(const std::shared_ptr<ReleaseStateStore>& store, std::uint64_t seq,
                        std::string_view version) {
    ReleaseCursor cursor;
    cursor.seq = seq;
    cursor.version = std::string(version);
    return store->commit(cursor_key(), cursor).has_value();
}

inline std::uint64_t cursor_seq(const std::shared_ptr<ReleaseStateStore>& store,
                                const CursorKey& key) {
    auto cursor = store->last_seen(key);
    if (!cursor) {
        ++g_failures;
        return 0;
    }
    return cursor->seq;
}

}  // namespace fns_updater_test
