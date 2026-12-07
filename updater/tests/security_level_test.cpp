// WP-9 降维兼容轮：两档信任根的判定面。
// 要钉住的是「Simple 只多接受完全无签名这一种形态」——带签名的内容在两档下必须走同一条
// 验签路径，且验签不过时解析一次都不许发生（CountingProfile 的计数就是这条不变式的探针）。
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/http.h"
#include "fns/updater/updater.h"
#include "updater_test_support.h"

int g_failures = 0;

namespace {

using namespace fns_updater_test;
using fns::updater::AuthChallenge;
using fns::updater::HttpClient;
using fns::updater::HttpHeaderEntry;
using fns::updater::HttpResponse;
using fns::updater::Keyring;
using fns::updater::ReleaseStateStore;
using fns::updater::SecurityLevel;
using fns::updater::StreamRequest;
using fns::updater::UpdateError;
using fns::updater::UpdaterOptions;
using fns::updater::make_file_release_state_store;
using fns::updater::url_is_https;

// 记录请求头的取数桩：只有覆写了带 headers 的 get() 才收得到鉴权头，
// 因此「头真的传到了传输层」与「传了但被默认实现丢掉」在本桩下是两种可区分的结果。
class HeaderClient final : public HttpClient {
   public:
    HeaderClient(std::string body, int status = 200)
        : body_(std::move(body)), status_(status) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        ++plain_calls;
        return response();
    }

    std::expected<HttpResponse, UpdateError> get(std::string_view url,
                                                 const std::vector<HttpHeaderEntry>& headers) override {
        ++requests;
        last_url = std::string(url);
        last_headers = headers;
        return response();
    }

    std::expected<void, UpdateError> get_stream(const StreamRequest&, const fns::updater::HttpChunkSink&,
                                                std::stop_token) override {
        ++stream_calls;
        return {};
    }

    int requests = 0;
    int plain_calls = 0;
    int stream_calls = 0;
    std::string last_url;
    std::vector<HttpHeaderEntry> last_headers;

   private:
    std::expected<HttpResponse, UpdateError> response() {
        HttpResponse out;
        out.status = status_;
        out.body = body_;
        return out;
    }

    std::string body_;
    int status_;
};

// Simple 档的裸清单选项：不登记密钥（登记了就必须带签名，见 §"剥签名"用例）。
UpdaterOptions simple_options(std::string_view feed_url = "https://example.test/feed.json") {
    UpdaterOptions opts;
    opts.feed_url = std::string(feed_url);
    opts.product = "demo";
    opts.current_version = Version{1, 4, 1};
    opts.security_level = SecurityLevel::Simple;
    return opts;
}

std::shared_ptr<ReleaseStateStore> memory_store(const std::filesystem::path& dir) {
    return make_file_release_state_store((dir / "state.json").string());
}

std::filesystem::path scratch(const char* tag) {
    static int seq = 0;
    const auto dir = std::filesystem::temp_directory_path() /
                     (std::string("fns-sec-") + tag + "-" + std::to_string(++seq));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

// 1) 地址方案判定：大小写不敏感、前缀严格。
void test_https_predicate() {
    CHECK(url_is_https("https://example.test/feed.json"));
    CHECK(url_is_https("HTTPS://example.test/feed.json"));
    CHECK(!url_is_https("http://example.test/feed.json"));
    CHECK(!url_is_https("ftp://example.test/feed.json"));
    CHECK(!url_is_https("https"));
    CHECK(!url_is_https(""));
    CHECK(!url_is_https("not-a-url"));
}

// 2) 头部组装：静态头在前、动态头在后；空名头被丢掉；回调否决＝false。
void test_header_composition() {
    std::vector<HttpHeaderEntry> out;
    const std::vector<HttpHeaderEntry> statics = {{"Authorization", "Bearer static"}};
    CHECK(fns::updater::compose_request_headers("https://example.test/x", statics, {}, out));
    CHECK(out.size() == 1);
    CHECK(out[0].name == "Authorization");

    const AuthChallenge add = [](std::string_view, std::vector<HttpHeaderEntry>& headers) {
        headers.push_back({"X-Nonce", "7"});
        headers.push_back({"", "空名必须被丢掉"});
        return true;
    };
    CHECK(fns::updater::compose_request_headers("https://example.test/x", statics, add, out));
    CHECK(out.size() == 2);
    CHECK(out[0].name == "Authorization");
    CHECK(out[1].name == "X-Nonce");

    const AuthChallenge veto = [](std::string_view, std::vector<HttpHeaderEntry>&) { return false; };
    CHECK(!fns::updater::compose_request_headers("https://example.test/x", statics, veto, out));
}

// 3) Simple ＋ 裸清单：整条链走通（含渠道、降级、游标推进），零凭据即可用。
void test_simple_accepts_bare_feed() {
    const auto dir = scratch("bare");
    auto opts = simple_options();
    auto client = std::make_shared<HeaderClient>(payload_json("1.4.2", 7));
    auto store = memory_store(dir.c_str());
    auto counting = std::make_shared<CountingProfile>();
    fns::updater::AutoUpdater updater(opts, client, store, counting);

    auto checked = updater.check_for_updates();
    CHECK(checked.has_value());
    CHECK(checked.has_value() && checked->has_value());
    CHECK(checked.has_value() && checked->has_value() && checked->has_value() &&
          (*checked)->release_seq == 7);
    CHECK(client->requests == 1);
    // 游标确实前移＝Simple 没有跳过防重放判定。
    CHECK(cursor_seq(store, cursor_key()) == 7);
    CHECK(counting->parse_calls == 1);
    std::filesystem::remove_all(dir);
}

// 4) Simple 的降级与谱系判定不因档位而松动。
void test_simple_keeps_downgrade_and_schema_gates() {
    const auto dir = scratch("simple-gates");
    auto opts = simple_options();
    auto store = memory_store(dir.c_str());
    {
        auto client = std::make_shared<HeaderClient>(payload_json("1.3.0", 9));
        fns::updater::AutoUpdater updater(opts, client, store);
        CHECK_ERR(updater.check_for_updates(), UpdateError::DowngradeRejected, "simple 降级");
    }
    {
        auto client = std::make_shared<HeaderClient>(v1_payload_json());
        fns::updater::AutoUpdater updater(opts, client, store);
        CHECK_ERR(updater.check_for_updates(), UpdateError::UnsupportedSchema, "simple 吃 v1 清单");
    }
    std::filesystem::remove_all(dir);
}

// 5) Simple ＋ 明文清单地址：先于任何网络动作挡下（requests 必须为 0）。
void test_simple_blocks_plain_feed() {
    const auto dir = scratch("plain");
    auto opts = simple_options("http://example.test/feed.json");
    auto client = std::make_shared<HeaderClient>(payload_json("1.4.2", 7));
    auto store = memory_store(dir.c_str());
    fns::updater::AutoUpdater updater(opts, client, store);
    CHECK_ERR(updater.check_for_updates(), UpdateError::InsecureTransport, "明文清单");
    CHECK(client->requests == 0);
    std::filesystem::remove_all(dir);
}

// 6) 带签名的内容在两档下走同一条验签路径：篡改信封一律 SignatureInvalid，
//    且 Simple 不放行「验不过的签名」。
void test_signed_path_identical_in_both_levels() {
    const auto body = signed_body(kSecretHex, payload_json("1.4.2", 7));
    const auto broken = tampered(body, payload_json("9.9.9", 7));
    for (const SecurityLevel level : {SecurityLevel::Simple, SecurityLevel::High}) {
        const auto dir = scratch(level == SecurityLevel::Simple ? "sig-simple" : "sig-high");
        auto opts = base_options();
        opts.security_level = level;
        opts.download_dir = (dir / "dl").string();
        opts.state_path = (dir / "state.json").string();
        auto store = memory_store(dir.c_str());
        auto counting = std::make_shared<CountingProfile>();

        auto good = std::make_shared<HeaderClient>(body);
        {
            fns::updater::AutoUpdater updater(opts, good, store, counting);
            CHECK(updater.check_for_updates().has_value());
        }
        auto bad = std::make_shared<HeaderClient>(broken);
        {
            fns::updater::AutoUpdater updater(opts, bad, store, counting);
            CHECK_ERR(updater.check_for_updates(), UpdateError::SignatureInvalid, "篡改信封");
        }
        // 反向锚：验签不过时解析根本没发生（profile 一次都没被调用到坏内容上）。
        CHECK(counting->parse_calls == 1);
        std::filesystem::remove_all(dir);
    }
}

// 7) 「剥掉信封」不是合法的降级路径：Simple 下宿主登记了密钥，清单却不带签名＝拒绝。
//    不登记密钥才是「本机无凭据、按传输层与包体取证」的声明。
void test_simple_rejects_stripped_signature() {
    const auto dir = scratch("stripped");
    auto opts = simple_options();
    opts.keyring = manifest_keyring();  // 有钥＝这份分发本来就该是签名的
    auto client = std::make_shared<HeaderClient>(payload_json("1.4.2", 7));
    auto store = memory_store(dir.c_str());
    auto counting = std::make_shared<CountingProfile>();
    fns::updater::AutoUpdater updater(opts, client, store, counting);
    CHECK_ERR(updater.check_for_updates(), UpdateError::InvalidEnvelope, "剥签名");
    CHECK(client->requests == 1);
    CHECK(counting->parse_calls == 0);
    std::filesystem::remove_all(dir);
}

// 8) 信封形态合法但 base64 坏掉＝不当作「无签名」放行（否则等于给了第二条绕过路径）。
void test_broken_envelope_is_not_bare() {
    const auto dir = scratch("badb64");
    auto opts = simple_options();
    const std::string body = R"({"payload":"!!!","signature":"###"})";
    auto client = std::make_shared<HeaderClient>(body);
    auto store = memory_store(dir.c_str());
    fns::updater::AutoUpdater updater(opts, client, store);
    CHECK_ERR(updater.check_for_updates(), UpdateError::InvalidBase64, "坏 base64 信封");
    std::filesystem::remove_all(dir);
}

// 9) High 档（＝重建后的既有行为）不接受裸清单：档位差异只在「多接受一种形态」。
void test_high_requires_envelope() {
    const auto dir = scratch("high-bare");
    auto opts = simple_options();
    opts.security_level = SecurityLevel::High;  // 有意留空 keyring：High 必须先报信封问题
    auto client = std::make_shared<HeaderClient>(payload_json("1.4.2", 7));
    auto store = memory_store(dir.c_str());
    fns::updater::AutoUpdater updater(opts, client, store);
    CHECK_ERR(updater.check_for_updates(), UpdateError::InvalidEnvelope, "high 吃裸清单");
    std::filesystem::remove_all(dir);
}

// 10) 鉴权头与鉴权回调：静态头带到传输层；回调否决＝请求根本不发起。
void test_auth_headers_and_veto() {
    const auto dir = scratch("auth");
    auto opts = simple_options();
    opts.headers = {{"Authorization", "Bearer t"}};
    auto store = memory_store(dir.c_str());

    auto client = std::make_shared<HeaderClient>(payload_json("1.4.2", 7));
    fns::updater::AutoUpdater updater(opts, client, store);
    CHECK(updater.check_for_updates().has_value());
    CHECK(client->last_headers.size() == 1);
    CHECK(!client->last_headers.empty() && client->last_headers[0].value == "Bearer t");
    // 档位→取包策略的接线（下载层的门与包体证据都由这一格驱动）：Simple＝HTTPS＋包体签名。
    CHECK(updater.downloader().policy().require_https);
    CHECK(updater.downloader().policy().trust == fns::updater::PackageTrustPolicy::RequirePlatformSignature);
    CHECK(updater.downloader().policy().headers.size() == 1);

    // High 档保持既有取包行为：不强制 HTTPS、包体只按摘要定判。
    auto high_opts = opts;
    high_opts.security_level = SecurityLevel::High;
    high_opts.keyring = manifest_keyring();
    auto high_client = std::make_shared<HeaderClient>(
        signed_body(kSecretHex, payload_json("1.5.0", 8)));
    fns::updater::AutoUpdater high(high_opts, high_client, store);
    CHECK(!high.downloader().policy().require_https);
    CHECK(high.downloader().policy().trust == fns::updater::PackageTrustPolicy::DigestOnly);

    // 回调否决：AuthFailed，且一次请求都不发（token 过期的私有源不该被匿名重试打到）。
    auto veto_opts = opts;
    veto_opts.feed_url = "https://private.test/feed.json";
    veto_opts.auth = [](std::string_view, std::vector<HttpHeaderEntry>&) { return false; };
    auto veto_client = std::make_shared<HeaderClient>(payload_json("1.4.2", 7));
    fns::updater::AutoUpdater vetoed(veto_opts, veto_client, store);
    CHECK_ERR(vetoed.check_for_updates(), UpdateError::AuthFailed, "鉴权否决");
    CHECK(veto_client->requests == 0);

    // 回调放行动态头：与静态头一起到达传输层。
    auto dyn_opts = opts;
    dyn_opts.auth = [](std::string_view, std::vector<HttpHeaderEntry>& headers) {
        headers.push_back({"X-Signature", "sig"});
        return true;
    };
    auto dyn_client = std::make_shared<HeaderClient>(payload_json("1.6.0", 11));
    fns::updater::AutoUpdater dynamic(dyn_opts, dyn_client, store);
    CHECK(dynamic.check_for_updates().has_value());
    CHECK(dyn_client->last_headers.size() == 2);
    std::filesystem::remove_all(dir);
}

// 11) 默认档＝Simple：开箱零凭据能吃裸清单，且默认就带 HTTPS 硬门。
// 本用例刻意不给 security_level 赋值——翻回 High 会让这里先红，而不是等用户接完才发现要配密钥。
void test_default_tier_is_simple() {
    UpdaterOptions opts;
    CHECK(opts.security_level == SecurityLevel::Simple);
    CHECK(opts.keyring.empty());
    CHECK(opts.headers.empty());
    CHECK(!static_cast<bool>(opts.auth));
    opts.feed_url = "https://example.test/feed.json";
    opts.product = "demo";
    opts.current_version = Version{1, 4, 1};

    const auto dir = scratch("default");
    auto store = memory_store(dir.c_str());
    auto counting = std::make_shared<CountingProfile>();
    auto client = std::make_shared<HeaderClient>(payload_json("1.4.2", 7));
    fns::updater::AutoUpdater updater(opts, client, store, counting);
    auto checked = updater.check_for_updates();
    CHECK(checked.has_value());
    CHECK(checked.has_value() && checked->has_value());
    CHECK(counting->parse_calls == 1);

    // 默认档不放行明文：不读清单也不发请求，避免「默认＝更松」的误读。
    auto plain = std::make_shared<HeaderClient>(payload_json("1.4.2", 8));
    UpdaterOptions http_opts = opts;
    http_opts.feed_url = "http://example.test/feed.json";
    fns::updater::AutoUpdater http_updater(http_opts, plain, store);
    CHECK_ERR(http_updater.check_for_updates(), UpdateError::InsecureTransport, "默认档明文清单");
    CHECK(plain->requests == 0);
    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    test_https_predicate();
    test_header_composition();
    test_simple_accepts_bare_feed();
    test_simple_keeps_downgrade_and_schema_gates();
    test_simple_blocks_plain_feed();
    test_signed_path_identical_in_both_levels();
    test_simple_rejects_stripped_signature();
    test_broken_envelope_is_not_bare();
    test_high_requires_envelope();
    test_auth_headers_and_veto();
    test_default_tier_is_simple();
    std::printf("security_level_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
