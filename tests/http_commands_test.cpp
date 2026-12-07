// http.fetch 命令测试（#9 WP2）：payload 守卫、origin 白名单（含默认端口/大小写）、
// 逐跳重定向环（相对 Location／换源拦截／跳数上限／307 保体／无 Location 终局）、
// 响应信封（头合并／上限截断／UTF-8 边界）、传输错误映射与自持 deadline（§2 D4），
// 外加 LocalHttpServer 环回口的真系统传输重定向跟随。Fake 经 transport_factory 注入。
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "fns/kernel/http_commands.h"
#include "fns/kernel/http_transport.h"
#include "local_http_server.h"

namespace {

int g_failures = 0;

}  // namespace

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                    \
        }                                                                    \
    } while (false)

namespace {

using fns::kernel::CommandError;
using fns::kernel::CommandRegistry;
using fns::kernel::CommandResult;
using fns::kernel::HttpError;
using fns::kernel::HttpHeaderEntry;
using fns::kernel::HttpRequest;
using fns::kernel::HttpResponse;
using fns::kernel::HttpTransport;
using fns::kernel::HttpCommandOptions;
using fns::kernel::register_http_commands;
using fns::kernel::resolve_redirect_location;
using fns::kernel::url_origin;
namespace server = fns_test_support;

bool contains(const std::string& haystack, std::string_view needle) {
    return haystack.find(needle) != std::string::npos;
}

struct Step {
    std::optional<HttpError> error;
    HttpResponse response;
};

struct Recorder {
    std::vector<HttpRequest> seen;
    std::vector<Step> steps;
    std::size_t index = 0;
    int delay_ms = 0;
    // 换剧本必须连指针与观测一起复位（前案残留 index＝假剧本耗尽）。
    void script(std::vector<Step> s) {
        steps = std::move(s);
        seen.clear();
        index = 0;
    }
};

class FakeTransport final : public HttpTransport {
   public:
    explicit FakeTransport(std::shared_ptr<Recorder> rec) : rec_(std::move(rec)) {}

    std::expected<HttpResponse, HttpError> send(const HttpRequest& request) override {
        rec_->seen.push_back(request);
        if (rec_->delay_ms > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(rec_->delay_ms));
        }
        if (rec_->index >= rec_->steps.size()) {
            return std::unexpected(HttpError::Network);  // 剧本耗尽＝不应再发请求。
        }
        const Step& step = rec_->steps[rec_->index++];
        if (step.error) {
            return std::unexpected(*step.error);
        }
        return step.response;
    }

    std::expected<int, HttpError> stream(const HttpRequest&, const fns::kernel::HttpChunkSink&,
                                         std::stop_token, const fns::kernel::HttpHeadSink&) override {
        return std::unexpected(HttpError::UnsupportedPlatform);
    }

   private:
    std::shared_ptr<Recorder> rec_;
};

HttpCommandOptions base_options(std::shared_ptr<Recorder> rec,
                                std::vector<std::string> allowed) {
    HttpCommandOptions options;
    options.allowed_hosts = std::move(allowed);
    options.transport_factory = [rec] { return std::make_unique<FakeTransport>(rec); };
    return options;
}

Step ok_step(std::string body, std::vector<HttpHeaderEntry> headers = {}) {
    Step step;
    step.response.status = 200;
    step.response.body = std::move(body);
    step.response.headers = std::move(headers);
    return step;
}

Step redirect_step(int status, std::string location) {
    Step step;
    step.response.status = status;
    step.response.body = "moved";
    step.response.headers = {{"Location", std::move(location)}};
    return step;
}

CommandResult invoke(CommandRegistry& registry, std::string payload) {
    return registry.invoke("http.fetch", payload);
}

std::string url_payload(std::string_view url) {
    return "{\"url\":\"" + std::string(url) + "\"}";
}

void test_registration_and_payload_guards() {
    auto rec = std::make_shared<Recorder>();
    CommandRegistry registry;
    CHECK(register_http_commands(registry, base_options(rec, {"https://api.foo.com"})) == 1);
    // 同名重复注册＝跳过（fs 先例）。
    CHECK(register_http_commands(registry, base_options(rec, {"https://api.foo.com"})) == 0);

    const char* bad_payloads[] = {
        "not json",
        "[1,2]",
        "{}",
        "{\"url\":123}",
        "{\"url\":\"https://api.foo.com\",\"max\":1}",
        "{\"url\":\"https://api.foo.com\",\"method\":3}",
        "{\"url\":\"https://api.foo.com\",\"method\":\"GET; rm -rf /\"}",
        "{\"url\":\"https://api.foo.com\",\"method\":\"TRACE\"}",
        "{\"url\":\"https://api.foo.com\",\"headers\":[\"a\"]}",
        "{\"url\":\"https://api.foo.com\",\"headers\":{\"a\":1}}",
        "{\"url\":\"https://api.foo.com\",\"body\":{}}",
        "{\"url\":\"https://api.foo.com\",\"timeout_ms\":0}",
        "{\"url\":\"https://api.foo.com\",\"timeout_ms\":600001}",
        "{\"url\":\"https://api.foo.com\",\"timeout_ms\":\"1000\"}",
    };
    for (const char* payload : bad_payloads) {
        const auto result = invoke(registry, payload);
        CHECK(!result.has_value());
        if (!result) {
            CHECK(result.error().code == fns::kernel::Status::InvalidArgument);
        }
    }
    CHECK(rec->seen.empty());  // 守卫面不得触网。
}

void test_whitelist() {
    auto rec = std::make_shared<Recorder>();
    rec->script({ok_step("hi")});
    CommandRegistry registry;
    (void)register_http_commands(registry, base_options(rec, {"https://api.foo.com"}));

    const auto outside = invoke(registry, url_payload("https://evil.example/x"));
    CHECK(!outside);
    if (!outside) {
        CHECK(outside.error().code == fns::kernel::Status::Forbidden);
        CHECK(contains(outside.error().detail, "[http]"));
        CHECK(contains(outside.error().detail, "https://evil.example"));
    }
    // 非 http(s) 协议＝InvalidArgument（url 形态），不进白名单裁决。
    const auto file_scheme = invoke(registry, url_payload("file:///etc/passwd"));
    CHECK(!file_scheme);
    if (!file_scheme) {
        CHECK(file_scheme.error().code == fns::kernel::Status::InvalidArgument);
    }
    // 默认端口等价＋大小写不敏感 host；显式端口需全等。
    rec->script({ok_step("hi")});
    const auto porty = invoke(registry, url_payload("https://API.foo.com:443/Upper/Path"));
    CHECK(porty.has_value());
    const auto other_port = invoke(registry, url_payload("https://api.foo.com:8443/x"));
    CHECK(!other_port);
    if (!other_port) {
        CHECK(other_port.error().code == fns::kernel::Status::Forbidden);
    }
    CHECK(rec->seen.size() == 1);  // 白名单外不得发出请求。

    // 空白名单＝注册了也全 Forbidden（fail-closed）。
    auto rec2 = std::make_shared<Recorder>();
    CommandRegistry empty;
    CHECK(register_http_commands(empty, base_options(rec2, {})) == 1);
    const auto denied = invoke(empty, url_payload("https://api.foo.com/"));
    CHECK(!denied);
    if (!denied) {
        CHECK(denied.error().code == fns::kernel::Status::Forbidden);
    }
    CHECK(rec2->seen.empty());
}

void test_request_shape() {
    auto rec = std::make_shared<Recorder>();
    rec->script({ok_step("hi")});
    CommandRegistry registry;
    (void)register_http_commands(registry, base_options(rec, {"https://api.foo.com"}));
    const auto result = invoke(
        registry,
        "{\"url\":\"https://api.foo.com/x\",\"method\":\"post\",\"headers\":"
        "{\"X-Tag\":\"t1\",\"user-agent\":\"my-agent/9\"},\"body\":\"b0dy\"}");
    CHECK(result.has_value());
    CHECK(rec->seen.size() == 1);
    if (rec->seen.empty()) {
        return;
    }
    const HttpRequest& sent = rec->seen[0];
    CHECK(sent.method == "POST");           // 大写归一。
    CHECK(sent.body == "b0dy");             // 带体方法透传。
    CHECK(sent.user_agent == "my-agent/9"); // UA 摘出，不混入 headers。
    CHECK(sent.headers.size() == 1 && sent.headers[0].name == "X-Tag");
    CHECK(sent.max_redirects == 0);         // 逐跳环由命令层驱动。
    CHECK(sent.timeout_ms > 0 && sent.timeout_ms <= 30000);
    CHECK(sent.max_response_bytes == 2 * 1024 * 1024);

    // GET 携体＝体丢弃（传输层 GET 不带体）。
    rec->script({ok_step("hi")});
    (void)invoke(registry, "{\"url\":\"https://api.foo.com/x\",\"method\":\"GET\",\"body\":\"nope\"}");
    CHECK(rec->seen.size() == 1);
    if (rec->seen.size() == 1) {
        CHECK(rec->seen[0].method == "GET");
        CHECK(rec->seen[0].body.empty());
    }
}

void test_redirect_loop() {
    auto rec = std::make_shared<Recorder>();
    CommandRegistry registry;
    (void)register_http_commands(registry, base_options(rec, {"https://api.foo.com"}));

    // 相对 Location：302 → /final。
    rec->script({redirect_step(302, "/final"), ok_step("done")});
    const auto followed = invoke(registry, url_payload("https://api.foo.com/start"));
    CHECK(followed.has_value());
    CHECK(rec->seen.size() == 2);
    if (rec->seen.size() == 2) {
        CHECK(rec->seen[1].url == "https://api.foo.com/final");
        CHECK(followed && contains(*followed, "\"body\":\"done\""));
    }

    // 换源拦截：Location 指未声明 origin＝Forbidden，不发出第二跳。
    rec->script({redirect_step(302, "https://other.example/x")});
    const auto jumped = invoke(registry, url_payload("https://api.foo.com/start"));
    CHECK(!jumped);
    if (!jumped) {
        CHECK(jumped.error().code == fns::kernel::Status::Forbidden);
        CHECK(contains(jumped.error().detail, "1"));  // 「第 1 跳」语境。
    }
    CHECK(rec->seen.size() == 1);

    // 跳数上限：默认 5＝第 6 个重定向响应 Forbidden。
    rec->script({});
    for (int i = 0; i < 10; ++i) {
        rec->steps.push_back(redirect_step(302, "/hop"));
    }
    const auto looped = invoke(registry, url_payload("https://api.foo.com/start"));
    CHECK(!looped);
    if (!looped) {
        CHECK(looped.error().code == fns::kernel::Status::Forbidden);
        CHECK(contains(looped.error().detail, "超过 5 跳"));
    }
    CHECK(rec->seen.size() == 6);

    // 301 的 POST＝改判 GET 弃体；307 保方法保体。
    rec->script({redirect_step(301, "/moved"), ok_step("m")});
    (void)invoke(registry,
                 "{\"url\":\"https://api.foo.com/a\",\"method\":\"POST\",\"body\":\"x\"}");
    CHECK(rec->seen.size() == 2);
    if (rec->seen.size() == 2) {
        CHECK(rec->seen[1].method == "GET");
        CHECK(rec->seen[1].body.empty());
    }
    rec->script({redirect_step(307, "/moved"), ok_step("m")});
    (void)invoke(registry,
                 "{\"url\":\"https://api.foo.com/a\",\"method\":\"POST\",\"body\":\"x\"}");
    CHECK(rec->seen.size() == 2);
    if (rec->seen.size() == 2) {
        CHECK(rec->seen[1].method == "POST");
        CHECK(rec->seen[1].body == "x");
    }

    // 无 Location 的 3xx＝最终响应原样返回。
    rec->script({ok_step("raw", {{"X-Note", "n"}})});
    rec->steps[0].response.status = 304;
    const auto final304 = invoke(registry, url_payload("https://api.foo.com/noloc"));
    CHECK(final304.has_value());
    if (final304) {
        CHECK(contains(*final304, "\"status\":304"));
    }
}

void test_response_envelope() {
    auto rec = std::make_shared<Recorder>();
    CommandRegistry registry;
    auto options = base_options(rec, {"https://api.foo.com"});
    options.max_response_bytes = 1024;
    (void)register_http_commands(registry, options);

    // 头合并：同名多值（set-cookie）＝数组；转义回环。
    rec->script({ok_step("a\"b", {{"Content-Type", "text/plain"},
                                   {"Set-Cookie", "a=1"},
                                   {"set-cookie", "b=2"}})});
    const auto result = invoke(registry, url_payload("https://api.foo.com/x"));
    CHECK(result.has_value());
    if (result) {
        CHECK(contains(*result, "\"status\":200"));
        CHECK(contains(*result, "\"Content-Type\":\"text/plain\""));
        CHECK(contains(*result, "\"Set-Cookie\":[\"a=1\",\"b=2\"]"));
        CHECK(contains(*result, "a\\\"b"));
        CHECK(contains(*result, "\"truncated\":false"));
    }

    // 截断旗原样透传。
    rec->script({ok_step("short")});
    rec->steps[0].response.truncated = true;
    const auto cut = invoke(registry, url_payload("https://api.foo.com/x"));
    CHECK(cut.has_value());
    if (cut) {
        CHECK(contains(*cut, "\"truncated\":true"));
    }

    // 非法 UTF-8＝Failed，detail 逐字为设计稿边界文本。
    rec->script({ok_step(std::string("bin") + static_cast<char>(0xFF) + "ary")});
    const auto binary = invoke(registry, url_payload("https://api.foo.com/x"));
    CHECK(!binary);
    if (!binary) {
        CHECK(binary.error().code == fns::kernel::Status::Failed);
        CHECK(binary.error().detail == "response body is not valid UTF-8 (binary not supported yet)");
    }
    // 合法多字节通过（0xC2 起 2 字节、过长 C0 80 拒绝）。
    rec->script({ok_step("中文")});
    const auto utf8 = invoke(registry, url_payload("https://api.foo.com/x"));
    CHECK(utf8.has_value());
    rec->script({ok_step(std::string("\xC0\x80"))});
    const auto overlong = invoke(registry, url_payload("https://api.foo.com/x"));
    CHECK(!overlong);
}

void test_transport_errors_and_deadline() {
    auto rec = std::make_shared<Recorder>();
    CommandRegistry registry;
    (void)register_http_commands(registry, base_options(rec, {"https://api.foo.com"}));

    rec->script({{HttpError::Network, {}}});
    const auto net = invoke(registry, url_payload("https://api.foo.com/x"));
    CHECK(!net);
    if (!net) {
        CHECK(net.error().code == fns::kernel::Status::Failed);
        CHECK(contains(net.error().detail, "network"));
    }

    rec->script({{HttpError::UnsupportedPlatform, {}}});
    const auto unsupported = invoke(registry, url_payload("https://api.foo.com/x"));
    CHECK(!unsupported);
    if (!unsupported) {
        CHECK(unsupported.error().code == fns::kernel::Status::NotSupported);
    }

    // §2 D4 自持 deadline：fake 每跳耗时 60 ms，payload timeout 1 ms＝首跳后到点。
    rec->delay_ms = 60;
    rec->script({redirect_step(302, "/again"), redirect_step(302, "/again"), ok_step("late")});
    const auto slow = invoke(registry,
                             "{\"url\":\"https://api.foo.com/x\",\"timeout_ms\":1}");
    CHECK(!slow);
    if (!slow) {
        CHECK(contains(slow.error().detail, "超时"));
    }
    rec->delay_ms = 0;

    // 网络错误恰逢 deadline 已过＝报超时（不再谎报网络失败）。
    rec->delay_ms = 40;
    rec->script({{HttpError::Network, {}}});
    const auto raced = invoke(registry, "{\"url\":\"https://api.foo.com/x\",\"timeout_ms\":20}");
    CHECK(!raced);
    if (!raced) {
        CHECK(contains(raced.error().detail, "超时"));
    }
    rec->delay_ms = 0;
}

void test_pure_helpers() {
    CHECK(url_origin("https://api.foo.com:443/x?y=1#z") == "https://api.foo.com");
    CHECK(url_origin("http://h:8080/a") == "http://h:8080");
    CHECK(url_origin("ftp://h/x") == std::nullopt);
    CHECK(url_origin("/relative") == std::nullopt);

    const std::string base = "https://api.foo.com/dir/page?keep=1";
    CHECK(resolve_redirect_location(base, "/top") == "https://api.foo.com/top");
    CHECK(resolve_redirect_location(base, "sibling") == "https://api.foo.com/dir/sibling");
    CHECK(resolve_redirect_location(base, "../up") == "https://api.foo.com/up");
    CHECK(resolve_redirect_location(base, "./same") == "https://api.foo.com/dir/same");
    CHECK(resolve_redirect_location(base, "//cdn.foo.com/x") == "https://cdn.foo.com/x");
    CHECK(resolve_redirect_location(base, "https://x.y/z") == "https://x.y/z");
    CHECK(resolve_redirect_location(base, "/p?q=2#frag") == "https://api.foo.com/p?q=2");
    CHECK(resolve_redirect_location(base, "   ") == std::nullopt);
    CHECK(resolve_redirect_location(base, "#frag") == std::nullopt);
}

void test_real_transport_loopback() {
    server::LocalHttpServer http;
    if (!http.ok()) {
        std::fprintf(stderr, "http_commands_test: 环回服务不可用，跳过真传输用例\n");
        return;
    }
    // 可用性探针：系统传输缺失（libcurl 缺位平台）＝跳过而非失败。
    CommandRegistry probe;
    HttpCommandOptions probe_options;
    probe_options.allowed_hosts = {"http://127.0.0.1:" + std::to_string(http.port())};
    (void)register_http_commands(probe, probe_options);
    server::RouteSpec direct;
    direct.body = "final-ok";
    http.add_route("/final", direct);
    const auto first = invoke(probe, url_payload(http.url("/final")));
    if (!first && contains(first.error().detail, "平台")) {
        std::fprintf(stderr, "http_commands_test: 平台无系统 http 传输，跳过真传输用例\n");
        return;
    }
    CHECK(first.has_value());

    // 真传输重定向环：/start 302 → 相对 /final（系统实现必须已关自动跟随）。
    server::RouteSpec redirect;
    redirect.status = 302;
    redirect.status_text = "Found";
    redirect.location = "/final";
    redirect.body = "moved";
    http.add_route("/start", redirect);
    const auto followed = invoke(probe, url_payload(http.url("/start")));
    CHECK(followed.has_value());
    if (followed) {
        CHECK(contains(*followed, "\"status\":200"));
        CHECK(contains(*followed, "final-ok"));
    }

    // 跳出白名单的 Location＝Forbidden（不触网，真传输同路径）。
    server::RouteSpec escape;
    escape.status = 302;
    escape.status_text = "Found";
    escape.location = "http://198.51.100.7/x";  // TEST-NET-2，不可路由。
    http.add_route("/escape", escape);
    const auto denied = invoke(probe, url_payload(http.url("/escape")));
    CHECK(!denied);
    if (!denied) {
        CHECK(denied.error().code == fns::kernel::Status::Forbidden);
    }

    // 响应体上限：1500 B 体、上限 1024＝截断（截断闸门在传输层，真实现验证）。
    server::RouteSpec big;
    big.body = std::string(1500, 'A');
    http.add_route("/big", big);
    CommandRegistry capped_registry;
    HttpCommandOptions capped_options;
    capped_options.allowed_hosts = {"http://127.0.0.1:" + std::to_string(http.port())};
    capped_options.max_response_bytes = 1024;
    (void)register_http_commands(capped_registry, capped_options);
    const auto capped = invoke(capped_registry, url_payload(http.url("/big")));
    CHECK(capped.has_value());
    if (capped) {
        CHECK(contains(*capped, std::string(1024, 'A')));
        CHECK(!contains(*capped, std::string(1025, 'A')));
        CHECK(contains(*capped, "\"truncated\":true"));
    }
}

}  // namespace

int main() {
    test_registration_and_payload_guards();
    test_whitelist();
    test_request_shape();
    test_redirect_loop();
    test_response_envelope();
    test_transport_errors_and_deadline();
    test_pure_helpers();
    test_real_transport_loopback();
    if (g_failures == 0) {
        std::printf("http_commands_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "http_commands_test: %d failure(s)\n", g_failures);
    return 1;
}
