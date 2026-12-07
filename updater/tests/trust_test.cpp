// WP-3 信任根验收（方案 §11.2 C 的①②两条）：
//   ① 篡改 payload ⇒ SignatureInvalid，且 profile 一次都不被调用（先验签后解析不是口头约定）；
//   ② release_seq 回滚保护：回退拒、同序号同版本幂等放行、同序号换包拒、游标只增不回。
// 另含：v1 清单被明确拒绝（UnsupportedSchema）、渠道过滤不污染游标、降级拒绝、空 keyring。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base64.h"
#include "fns/crypto/signature.h"
#include "fns/updater/error.h"
#include "fns/updater/http.h"
#include "fns/updater/keyring.h"
#include "fns/updater/manifest.h"
#include "fns/updater/state.h"
#include "fns/updater/updater.h"

namespace {

int g_failures = 0;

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

using fns::updater::AutoUpdater;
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
constexpr std::string_view kSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
constexpr std::string_view kOtherSecretHex =
    "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"
    "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c";

std::vector<std::byte> secret_of(std::string_view hex) {
    auto decoded = fns::crypto::decode_hex(hex);
    if (!decoded) {
        ++g_failures;
        return {};
    }
    return *decoded;
}

std::string public_hex_of(std::string_view secret_hex) {
    const auto secret = secret_of(secret_hex);
    return fns::crypto::encode_hex(std::span<const std::byte>(secret).subspan(32, 32));
}

std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out;
    out.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        out[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return out;
}

std::string b64(std::string_view text) {
    const auto bytes = bytes_of(text);
    return fns::updater::base64_encode(std::span<const std::byte>(bytes));
}

// 64 字节全零摘要的 base64：仅让清单形态合法，摘要真值校验在 WP-4 的下载用例里。
std::string fake_sha512() {
    return fns::updater::base64_encode(std::vector<std::byte>(64));
}

std::string payload_json(std::string_view version, std::uint64_t seq,
                         std::string_view channel = "stable", std::string_view product = "demo",
                         std::string_view format = "fns-v2", int schema = 2) {
    return "{\"schema\":" + std::to_string(schema) + ",\"format\":\"" + std::string(format) +
           "\",\"product\":\"" + std::string(product) + "\",\"version\":\"" + std::string(version) +
           "\",\"release_seq\":" + std::to_string(seq) + ",\"channel\":\"" + std::string(channel) +
           "\",\"releaseNotes\":\"note " + std::string(version) +
           "\",\"files\":[{\"url\":\"https://example.test/app.exe\",\"sha512\":\"" + fake_sha512() +
           "\",\"size\":4096,\"platform\":\"windows\"}]}";
}

// 用指定私钥对 payload 原始字节签名，产出外层信封 JSON。
std::string signed_body(std::string_view secret_hex, std::string_view payload,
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
std::string tampered(std::string_view body, std::string_view replacement) {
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

Keyring manifest_keyring(std::string_view key_id = "k1") {
    Keyring keyring;
    SigningKey key;
    key.key_id = std::string(key_id);
    key.purpose = KeyPurpose::Manifest;
    key.public_key_hex = public_hex_of(kSecretHex);
    if (!keyring.add(std::move(key))) {
        ++g_failures;
    }
    return keyring;
}

UpdaterOptions base_options() {
    UpdaterOptions options;
    options.feed_url = "https://example.test/feed.json";
    options.product = "demo";
    options.current_version = Version{1, 4, 1};
    options.keyring = manifest_keyring();
    return options;
}

// 本模块的 v2 游标键（product ＋ format ＋ channel）。
CursorKey cursor_key(std::string_view channel = "stable") {
    CursorKey key;
    key.product = "demo";
    key.format = "fns-v2";
    key.channel = channel == "beta" ? ReleaseChannel::Beta : ReleaseChannel::Stable;
    return key;
}

// 预置游标（同秒序号已见过）：具名构造避开函数式宏里的花括号逗号。
bool seed_cursor(const std::shared_ptr<ReleaseStateStore>& store, std::uint64_t seq,
                 std::string_view version) {
    ReleaseCursor cursor;
    cursor.seq = seq;
    cursor.version = std::string(version);
    return store->commit(cursor_key(), cursor).has_value();
}

std::uint64_t cursor_seq(const std::shared_ptr<ReleaseStateStore>& store, const CursorKey& key) {
    auto cursor = store->last_seen(key);
    if (!cursor) {
        ++g_failures;
        return 0;
    }
    return cursor->seq;
}

}  // namespace

int main() {
    const Version installed{1, 4, 1};
    const Version offered{1, 4, 2};

    // ① 篡改 payload ⇒ SignatureInvalid，且 profile 一次都没被调用。
    {
        const auto good = signed_body(kSecretHex, payload_json("1.4.2", 42));
        const auto bad = tampered(good, payload_json("9.9.9", 999));
        auto store = fns::updater::make_in_memory_release_state_store();
        auto profile = std::make_shared<CountingProfile>();
        auto options = base_options();
        AutoUpdater updater(options, std::make_shared<FakeClient>(bad), store, profile);
        CHECK_ERR(updater.check_for_updates(), UpdateError::SignatureInvalid, "篡改 payload");
        CHECK(profile->parse_calls == 0);    // 反向锚：解析被提前到验签之前时此处非 0
        CHECK(profile->supports_calls == 0);
        CHECK(cursor_seq(store, cursor_key()) == 0);  // 游标不得被污染
    }

    // ①b 签名来自另一把合法密钥 ⇒ SignatureInvalid，profile 仍未被调用。
    {
        const auto body = signed_body(kOtherSecretHex, payload_json("1.4.2", 42));
        auto profile = std::make_shared<CountingProfile>();
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body),
                            fns::updater::make_in_memory_release_state_store(), profile);
        CHECK_ERR(updater.check_for_updates(), UpdateError::SignatureInvalid, "错密钥");
        CHECK(profile->parse_calls == 0);
    }

    // ①c 合法清单走通，且 profile 确实被调用一次（证明上面的 0 不是整条链路没跑）。
    {
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42));
        auto profile = std::make_shared<CountingProfile>();
        auto store = fns::updater::make_in_memory_release_state_store();
        auto client = std::make_shared<FakeClient>(body);
        AutoUpdater updater(base_options(), client, store, profile);
        auto result = updater.check_for_updates();
        CHECK(result.has_value());
        // 返回型是 expected<optional<UpdateInfo>>：外层＝检查是否出错，内层＝是否有新版本。
        const bool offered_update = result.has_value() && result->has_value();
        CHECK(offered_update);
        Version got = installed;
        if (offered_update) {
            got = (*result)->version;
        }
        CHECK(got == offered);
        CHECK(profile->parse_calls == 1);
        CHECK(profile->supports_calls == 1);
        CHECK(client->requests == 1);
        CHECK(client->last_url == "https://example.test/feed.json");
        CHECK(cursor_seq(store, cursor_key()) == 42);
        auto cursor = store->last_seen(cursor_key());
        CHECK(cursor && cursor->version == "1.4.2");
    }

    // ② 序号回退 ⇒ ReplayDetected，游标保持前值（只增不回）。
    {
        auto store = fns::updater::make_in_memory_release_state_store();
        CHECK(seed_cursor(store, 42, "1.4.2"));
        const auto body = signed_body(kSecretHex, payload_json("1.4.1", 41));
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body), store);
        CHECK_ERR(updater.check_for_updates(), UpdateError::ReplayDetected, "序号回退");
        CHECK(cursor_seq(store, cursor_key()) == 42);
    }

    // ②b 同序号同版本 ⇒ 幂等放行（不报错、游标不再推进）；版本恰等于当前版本时报「无更新」。
    {
        auto store = fns::updater::make_in_memory_release_state_store();
        CHECK(seed_cursor(store, 42, "1.4.1"));
        const auto body = signed_body(kSecretHex, payload_json("1.4.1", 42));
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body), store);
        auto result = updater.check_for_updates();
        CHECK(result.has_value());
        CHECK(result && !result->has_value());  // 已是当前版本＝无更新，不是错误
        CHECK(cursor_seq(store, cursor_key()) == 42);
    }

    // ②c 同序号换版本 ⇒ ReplayDetected（同一 build 号发了不同包）。
    {
        auto store = fns::updater::make_in_memory_release_state_store();
        CHECK(seed_cursor(store, 42, "1.4.2"));
        const auto body = signed_body(kSecretHex, payload_json("1.4.3", 42));
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body), store);
        CHECK_ERR(updater.check_for_updates(), UpdateError::ReplayDetected, "同序号换包");
        CHECK(cursor_seq(store, cursor_key()) == 42);
    }

    // ②d 下载失败后重查同一新版本仍要放行（AlreadySeen 不得变成「无更新」以外的副作用）。
    {
        auto store = fns::updater::make_in_memory_release_state_store();
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42));
        AutoUpdater first(base_options(), std::make_shared<FakeClient>(body), store);
        auto r1 = first.check_for_updates();
        AutoUpdater second(base_options(), std::make_shared<FakeClient>(body), store);
        auto r2 = second.check_for_updates();
        CHECK(r1.has_value() && r1->has_value());
        CHECK(r2.has_value() && r2->has_value());
        CHECK(cursor_seq(store, cursor_key()) == 42);
    }

    // ③ v1 清单（schema 1、无 format）即便签名合法也必须拒绝，且不按 v2 语义解析。
    {
        const std::string v1 =
            "{\"schema\":1,\"product\":\"demo\",\"version\":\"1.4.2\",\"release_seq\":7,"
            "\"url\":\"https://example.test/setup.exe\",\"sha256\":\"" +
            std::string(64, '0') + "\",\"size\":4,\"notes\":\"v1\"}";
        const auto body = signed_body(kSecretHex, v1);
        auto profile = std::make_shared<CountingProfile>();
        auto store = fns::updater::make_in_memory_release_state_store();
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body), store, profile);
        CHECK_ERR(updater.check_for_updates(), UpdateError::UnsupportedSchema, "v1 清单");
        CHECK(profile->parse_calls == 0);
        CHECK(cursor_seq(store, cursor_key()) == 0);
    }

    // ④ 渠道：stable 订阅者收 beta ⇒ ChannelNotAllowed，且游标不被污染。
    {
        auto store = fns::updater::make_in_memory_release_state_store();
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42, "beta"));
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body), store);
        CHECK_ERR(updater.check_for_updates(), UpdateError::ChannelNotAllowed, "beta 挡在 stable 外");
        CHECK(cursor_seq(store, cursor_key("beta")) == 0);
    }

    // ④b 同一份 beta 清单，beta 订阅者放行（判定只取决于订阅侧）。
    {
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42, "beta"));
        auto options = base_options();
        options.channel = ReleaseChannel::Beta;
        AutoUpdater updater(options, std::make_shared<FakeClient>(body),
                            fns::updater::make_in_memory_release_state_store());
        auto result = updater.check_for_updates();
        CHECK(result.has_value());
        CHECK(result && result->has_value());
    }

    // ⑤ 降级（版本低于当前、序号前进）⇒ DowngradeRejected。
    {
        const auto body = signed_body(kSecretHex, payload_json("1.4.0", 40));
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body),
                            fns::updater::make_in_memory_release_state_store());
        CHECK_ERR(updater.check_for_updates(), UpdateError::DowngradeRejected, "降级");
    }

    // ⑥ 未登记密钥 ⇒ KeyNotFound（首轮没有「裸公钥兜底」这条旧路）。
    {
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42));
        auto options = base_options();
        options.keyring = Keyring{};
        AutoUpdater updater(options, std::make_shared<FakeClient>(body),
                            fns::updater::make_in_memory_release_state_store());
        CHECK_ERR(updater.check_for_updates(), UpdateError::KeyNotFound, "空 keyring");
    }

    // ⑦ 信封里 key_id 指向未登记的用途／编号 ⇒ KeyNotFound；缺 key_id 且仅一把 ⇒ 正常。
    {
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42), "k2");
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body),
                            fns::updater::make_in_memory_release_state_store());
        CHECK_ERR(updater.check_for_updates(), UpdateError::KeyNotFound, "未知 key_id");
    }

    // ⑧ 外层不是信封（明文清单）⇒ InvalidEnvelope，profile 不被调用。
    {
        auto profile = std::make_shared<CountingProfile>();
        const auto plain = payload_json("1.4.2", 42);
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(plain),
                            fns::updater::make_in_memory_release_state_store(), profile);
        CHECK_ERR(updater.check_for_updates(), UpdateError::InvalidEnvelope, "非信封");
        CHECK(profile->parse_calls == 0);
    }

    // ⑨ 非 200 ⇒ HttpStatus，不进入任何解析。
    {
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42));
        auto profile = std::make_shared<CountingProfile>();
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>(body, 404),
                            fns::updater::make_in_memory_release_state_store(), profile);
        CHECK_ERR(updater.check_for_updates(), UpdateError::HttpStatus, "404");
        CHECK(profile->parse_calls == 0);
    }

    // ⑩ 产物选择：windows 命中专属包；linux 无专属也不回退到 windows 包。
    {
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42));
        auto result = AutoUpdater(base_options(), std::make_shared<FakeClient>(body),
                                  fns::updater::make_in_memory_release_state_store())
                          .check_for_updates();
        CHECK(result.has_value() && result->has_value());
        if (result.has_value() && result->has_value()) {
            const UpdateInfo& info = **result;  // 外层 expected，内层 optional
            const auto win = fns::updater::select_artifact(info, "windows");
            const auto lin = fns::updater::select_artifact(info, "linux");
            CHECK(win.has_value());
            CHECK(win && win->url.find(".exe") != std::string::npos);
            CHECK(!lin.has_value());  // 反向锚：错平台静默回退＝把 .exe 下给 Linux
        }
    }

    std::printf("trust_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
