// WP-4 清单来源（feed）回归：注入源与 HTTP 源在信任根面前必须同形——
// 静态注入既不绕过验签，也不绕过 schema 认领；来源失败时不得再偷偷去抓 HTTP。
// HttpFeedSource 自身只负责「取回文本＋映射错误码」，不碰解码与验签。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/feed.h"
#include "fns/updater/state.h"
#include "fns/updater/updater.h"
#include "updater_test_support.h"

// 桩里的 CHECK／CHECK_ERR 经 extern 声明累加本 TU 的失败数（故定义在全局作用域）。
int g_failures = 0;

namespace {

using fns_updater_test::base_options;
using fns_updater_test::cursor_key;
using fns_updater_test::cursor_seq;
using fns_updater_test::FakeClient;
using fns_updater_test::kSecretHex;
using fns_updater_test::payload_json;
using fns_updater_test::signed_body;
using fns_updater_test::tampered;
using fns_updater_test::v1_payload_json;
using fns::updater::AutoUpdater;
using fns::updater::FeedSource;
using fns::updater::HttpHeaderEntry;
using fns::updater::HttpClient;
using fns::updater::HttpResponse;
using fns::updater::UpdateError;
using fns::updater::UpdaterOptions;

// 只会失败的来源：用来证明「来源报错＝整条检查报错」，不会退化成再发一次 HTTP。
class BrokenFeed final : public FeedSource {
   public:
    explicit BrokenFeed(UpdateError error) : error_(error) {}

    std::expected<std::string, UpdateError> fetch() override {
        ++calls;
        return std::unexpected(error_);
    }

    int calls = 0;

   private:
    UpdateError error_;
};

// get() 直接返回网络类错误的客户端（FakeClient 只发正常响应，覆盖不到这条透传路径）。
class FailingClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        ++requests;
        return std::unexpected(UpdateError::Network);
    }

    int requests = 0;
};

// 把两条 GET 重载分开计数的具名桩：带头重载的默认实现会退回无头版（`http.h:60-65`），
// 光靠 FakeClient 分不清源走的哪条路、头有没有真带上，所以凭据用例必须自己覆写两个重载。
class HeaderProbeClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        ++plain_calls;
        last_url = std::string(url);
        return reply();
    }

    std::expected<HttpResponse, UpdateError> get(std::string_view url,
                                                 const std::vector<HttpHeaderEntry>& headers) override {
        ++headed_calls;
        last_url = std::string(url);
        last_headers = headers;
        return reply();
    }

    int plain_calls = 0;
    int headed_calls = 0;
    std::string last_url;
    std::vector<HttpHeaderEntry> last_headers;

   private:
    std::expected<HttpResponse, UpdateError> reply() const {
        HttpResponse response;
        response.status = 200;
        response.body = body_;
        return response;
    }

    std::string body_ = "{\"payload\":\"AAA=\"}";
};

// 首个同名头的下标（无＝-1）：期望位置由桩收到的向量现算，不硬编码。
int header_at(const std::vector<HttpHeaderEntry>& headers, std::string_view name) {
    for (std::size_t i = 0; i < headers.size(); ++i) {
        if (headers[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// 同名头的条数：回调改写同名头应当只剩一条，追加会留下两条。
int header_count(const std::vector<HttpHeaderEntry>& headers, std::string_view name) {
    int found = 0;
    for (const auto& entry : headers) {
        found += entry.name == name ? 1 : 0;
    }
    return found;
}

}  // namespace

int main() {
    // ① 注入源命中：HTTP 里另放一份「序号 99」的合法信封，若注入被忽略就会读到 99。
    {
        const auto injected = signed_body(kSecretHex, payload_json("1.4.2", 42));
        const auto http_body = signed_body(kSecretHex, payload_json("1.9.9", 99));
        auto store = fns::updater::make_in_memory_release_state_store();
        auto client = std::make_shared<FakeClient>(http_body);
        UpdaterOptions options = base_options();
        AutoUpdater updater(options, client, store, nullptr,
                            fns::updater::make_static_feed_source(injected));
        auto result = updater.check_for_updates();
        CHECK(result.has_value());
        CHECK(result && result->has_value());
        std::string offered_version = "none";
        if (result && result->has_value()) {
            offered_version = fns::updater::format_version((*result)->version);
        }
        CHECK(offered_version == "1.4.2");     // 取的是注入的那份，不是 HTTP 那份
        CHECK(client->requests == 0);          // 反向锚：注入源存在时不得再抓 feed_url
        CHECK(cursor_seq(store, cursor_key()) == 42);
    }

    // ② 注入不绕过 schema 认领：v1 清单即便签名真实也 ⇒ UnsupportedSchema，游标不污染。
    {
        const auto body = signed_body(kSecretHex, v1_payload_json());
        auto profile = std::make_shared<fns_updater_test::CountingProfile>();
        auto store = fns::updater::make_in_memory_release_state_store();
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>("{}"), store, profile,
                            fns::updater::make_static_feed_source(body));
        CHECK_ERR(updater.check_for_updates(), UpdateError::UnsupportedSchema, "注入 v1 清单");
        CHECK(profile->parse_calls == 0);
        CHECK(cursor_seq(store, cursor_key()) == 0);
    }

    // ③ 注入不绕过验签：只换 payload 不重签 ⇒ SignatureInvalid。
    {
        const auto good = signed_body(kSecretHex, payload_json("1.4.2", 42));
        const auto bad = tampered(good, payload_json("9.9.9", 999));
        auto profile = std::make_shared<fns_updater_test::CountingProfile>();
        AutoUpdater updater(base_options(), std::make_shared<FakeClient>("{}"),
                            fns::updater::make_in_memory_release_state_store(), profile,
                            fns::updater::make_static_feed_source(bad));
        CHECK_ERR(updater.check_for_updates(), UpdateError::SignatureInvalid, "注入篡改");
        CHECK(profile->parse_calls == 0);
    }

    // ④ 来源失败＝整条检查失败，错误码原样透传，且绝不回落 HTTP。
    {
        auto client = std::make_shared<FakeClient>(signed_body(kSecretHex, payload_json("1.4.2", 42)));
        auto feed = std::make_shared<BrokenFeed>(UpdateError::IoError);
        AutoUpdater updater(base_options(), client,
                            fns::updater::make_in_memory_release_state_store(), nullptr, feed);
        CHECK_ERR(updater.check_for_updates(), UpdateError::IoError, "来源失败");
        CHECK(feed->calls == 1);
        CHECK(client->requests == 0);  // 双取＝同一轮可能混用两份清单，禁止
    }

    // ⑤ HttpFeedSource：200 逐字取回，url 用构造时那一个。
    {
        const std::string body = "{\"payload\":\"AAA=\"}";
        auto client = std::make_shared<FakeClient>(body);
        auto feed = fns::updater::make_http_feed_source(client, "https://example.test/feed.json");
        auto fetched = feed->fetch();
        CHECK(fetched.has_value());
        CHECK(fetched.has_value() && *fetched == body);
        CHECK(client->requests == 1);
        CHECK(client->last_url == "https://example.test/feed.json");
        // 可多次取用（轮询要复用同一对象）。
        CHECK(feed->fetch().has_value());
        CHECK(client->requests == 2);
    }

    // ⑥ HttpFeedSource：非 200 ⇒ HttpStatus（错误页 body 不得被当清单解析）。
    {
        auto client = std::make_shared<FakeClient>("<html>not found</html>", 404);
        auto feed = fns::updater::make_http_feed_source(client, "https://example.test/feed.json");
        const auto fetched = feed->fetch();
        CHECK(!fetched.has_value());
        CHECK(!fetched.has_value() && fetched.error() == UpdateError::HttpStatus);
    }

    // ⑦ HttpFeedSource：网络类错误原样透传，不改写成 HttpStatus。
    {
        auto client = std::make_shared<FailingClient>();
        auto feed = fns::updater::make_http_feed_source(client, "https://example.test/feed.json");
        const auto fetched = feed->fetch();
        CHECK(!fetched.has_value());
        CHECK(!fetched.has_value() && fetched.error() == UpdateError::Network);
        CHECK(client->requests == 1);
    }

    // ⑧ 端到端走 HTTP 源：与旧路径同形（取回→验签→解析→游标推进）。
    {
        const auto body = signed_body(kSecretHex, payload_json("1.4.2", 42));
        auto client = std::make_shared<FakeClient>(body);
        auto store = fns::updater::make_in_memory_release_state_store();
        AutoUpdater updater(base_options(), client, store, nullptr,
                            fns::updater::make_http_feed_source(client, base_options().feed_url));
        auto result = updater.check_for_updates();
        CHECK(result.has_value());
        CHECK(result && result->has_value());
        CHECK(client->requests == 1);
        CHECK(cursor_seq(store, cursor_key()) == 42);
    }

    // ⑨ 正向锚：登记静态头＋回调后，桩收到的是组装后的头——静态先入、回调追加动态头、
    // 同名由回调改写（只剩一条）。
    {
        auto client = std::make_shared<HeaderProbeClient>();
        auto feed = fns::updater::make_http_feed_source(
            client, "https://example.test/feed.json",
            std::vector<HttpHeaderEntry>{{"Authorization", "Bearer static"}, {"X-Trace", "keep"}},
            [](std::string_view, std::vector<HttpHeaderEntry>& headers) {
                headers.push_back({"X-Dynamic", "from-auth"});
                for (auto& entry : headers) {
                    if (entry.name == "Authorization") {
                        entry.value = "Bearer rewritten";
                    }
                }
                return true;
            });
        auto fetched = feed->fetch();
        CHECK(fetched.has_value());
        CHECK(client->headed_calls == 1);
        CHECK(client->plain_calls == 0);
        CHECK(client->last_headers.size() == 3zu);
        const int auth = header_at(client->last_headers, "Authorization");
        const int trace = header_at(client->last_headers, "X-Trace");
        const int dyn = header_at(client->last_headers, "X-Dynamic");
        CHECK(auth >= 0 && client->last_headers[auth].value == "Bearer rewritten");
        CHECK(header_count(client->last_headers, "Authorization") == 1);  // 改写而非追加
        CHECK(trace >= 0 && client->last_headers[trace].value == "keep");
        CHECK(dyn >= 0 && client->last_headers[dyn].value == "from-auth");
        CHECK(auth >= 0 && dyn >= 0 && auth < dyn);  // 静态头先入，动态头由回调追加在后
        CHECK(trace >= 0 && dyn >= 0 && trace < dyn);
    }

    // ⑩ 只给静态头（无回调）＝头逐字带到带头重载；只给回调（无静态头）＝动态头照样带上。
    {
        auto client = std::make_shared<HeaderProbeClient>();
        auto static_only = fns::updater::make_http_feed_source(
            client, "https://example.test/feed.json",
            std::vector<HttpHeaderEntry>{{"Private-Token", "tok"}});
        CHECK(static_only->fetch().has_value());
        CHECK(client->headed_calls == 1);
        CHECK(client->plain_calls == 0);
        CHECK(client->last_headers.size() == 1zu);
        CHECK(header_at(client->last_headers, "Private-Token") >= 0);

        auto auth_only = fns::updater::make_http_feed_source(
            client, "https://example.test/feed.json", std::vector<HttpHeaderEntry>{},
            [](std::string_view, std::vector<HttpHeaderEntry>& headers) {
                headers.push_back({"Authorization", "Bearer token"});
                return true;
            });
        CHECK(auth_only->fetch().has_value());
        CHECK(client->headed_calls == 2);
        CHECK(header_at(client->last_headers, "Authorization") >= 0);
    }

    // ⑪ 反向锚：不给凭据＝逐字旧行为，只调不带请求头的 get(url)；显式给空集合同形。
    {
        auto client = std::make_shared<HeaderProbeClient>();
        auto defaulted = fns::updater::make_http_feed_source(client, "https://example.test/feed.json");
        auto fetched = defaulted->fetch();
        CHECK(fetched.has_value());
        CHECK(fetched.has_value() && *fetched == "{\"payload\":\"AAA=\"}");
        CHECK(client->plain_calls == 1);
        CHECK(client->headed_calls == 0);
        CHECK(client->last_headers.empty());

        auto explicit_empty = fns::updater::make_http_feed_source(
            client, "https://example.test/feed.json", std::vector<HttpHeaderEntry>{}, nullptr);
        CHECK(explicit_empty->fetch().has_value());
        CHECK(client->plain_calls == 2);  // 判据是「有没有凭据」，不是「有没有写参数」
        CHECK(client->headed_calls == 0);
        CHECK(client->last_url == "https://example.test/feed.json");
    }

    // ⑫ 反向锚：回调否决＝AuthFailed 且请求根本不发起（两条重载计数都为 0）。
    {
        auto client = std::make_shared<HeaderProbeClient>();
        auto feed = fns::updater::make_http_feed_source(
            client, "https://example.test/feed.json",
            std::vector<HttpHeaderEntry>{{"X-Trace", "keep"}},
            [](std::string_view, std::vector<HttpHeaderEntry>&) { return false; });
        const auto fetched = feed->fetch();
        CHECK(!fetched.has_value());
        CHECK(!fetched.has_value() && fetched.error() == UpdateError::AuthFailed);
        CHECK(client->plain_calls == 0);
        CHECK(client->headed_calls == 0);
    }

    std::printf("feed_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
