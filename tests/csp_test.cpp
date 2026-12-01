// 安全加固：CSP meta 注入、app:// 本地源校验与资源包装。
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "fns/kernel/asset.h"
#include "fns/kernel/csp.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

bool contains(std::string_view text, std::string_view needle) {
    return text.find(needle) != std::string_view::npos;
}

std::size_t count_of(std::string_view text, std::string_view needle) {
    std::size_t count = 0;
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string_view::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

}  // namespace

int main() {
    using fns::kernel::has_csp_meta;
    using fns::kernel::inject_csp_meta;
    using fns::kernel::is_local_app_url;
    using fns::kernel::make_csp_asset_provider;
    using fns::kernel::make_memory_asset_provider;

    // 本地源校验：只接受 app:// 与空 authority / localhost。
    CHECK(is_local_app_url("app://localhost/index.html"));
    CHECK(is_local_app_url("APP://LocalHost/index.html"));
    CHECK(is_local_app_url("app:///index.html"));
    // 无斜杠时整段被视作 authority，非 localhost 即拒绝。
    CHECK(!is_local_app_url("app://index.html"));
    CHECK(!is_local_app_url("app://evil.example/index.html"));
    CHECK(!is_local_app_url("app://localhost:8080/index.html"));
    CHECK(!is_local_app_url("https://localhost/index.html"));
    CHECK(!is_local_app_url(""));

    // meta 注入：插入到 head 起始标签之后。
    const std::string html =
        "<!doctype html><html><head><title>x</title></head><body></body></html>";
    const std::string injected = inject_csp_meta(html, "default-src 'self'");
    CHECK(has_csp_meta(injected));
    CHECK(injected.find("<head><meta http-equiv=\"Content-Security-Policy\"") != std::string::npos);
    CHECK(injected.find("</head>") != std::string::npos);
    CHECK(injected.size() > html.size());

    // 无 head 时前置；重复注入保持幂等。
    const std::string bare = "<html><body>hi</body></html>";
    const std::string prefixed = inject_csp_meta(bare, "default-src 'none'");
    CHECK(prefixed.rfind("<meta ", 0) == 0);
    CHECK(inject_csp_meta(prefixed, "default-src 'none'") == prefixed);

    // 空策略即关闭注入。
    CHECK(inject_csp_meta(html, "") == html);

    // 资源包装：HTML 注入、脚本原样、缺失资源仍为空。
    std::map<std::string, std::string> files;
    files.emplace("index.html", html);
    files.emplace("app.js", "console.log(1);");
    const std::shared_ptr<fns::kernel::AssetProvider> inner =
        make_memory_asset_provider(std::move(files));
    const auto guarded = make_csp_asset_provider(inner, "default-src 'self'");

    const auto page = guarded->load("index.html");
    CHECK(page.has_value());
    CHECK(page.has_value() && contains(*page, "Content-Security-Policy"));
    const auto script = guarded->load("app.js");
    CHECK(script.has_value());
    CHECK(script.has_value() && *script == "console.log(1);");
    CHECK(!guarded->load("missing.html").has_value());

    // 空策略时不包装，原样返回传入提供者。
    CHECK(make_csp_asset_provider(inner, "") == inner);

    // 回环开发地址：仅 127.0.0.1 与 localhost 放行。
    using fns::kernel::is_loopback_dev_url;
    using fns::kernel::kDefaultCsp;
    using fns::kernel::kDevLoopbackCsp;
    using fns::kernel::select_content_security_policy;

    CHECK(is_loopback_dev_url("http://127.0.0.1:5173/"));
    CHECK(is_loopback_dev_url("https://localhost:5173/index.html"));
    CHECK(is_loopback_dev_url("HTTP://LOCALHOST"));
    CHECK(!is_loopback_dev_url("http://0.0.0.0:5173/"));
    CHECK(!is_loopback_dev_url("http://192.168.1.10:5173/"));
    CHECK(!is_loopback_dev_url("http://127.0.0.1.evil.example/"));
    CHECK(!is_loopback_dev_url("http://user@127.0.0.1/"));
    CHECK(!is_loopback_dev_url("app://localhost/index.html"));
    CHECK(!is_loopback_dev_url(""));
    CHECK(!is_loopback_dev_url("ws://127.0.0.1:5173"));

    // 开发态 + 回环 → 放宽策略；其余（含严格模式、非回环）→ 生产策略。
    CHECK(select_content_security_policy(kDefaultCsp, true, "http://127.0.0.1:5173/") ==
          std::string(kDevLoopbackCsp));
    CHECK(select_content_security_policy(kDefaultCsp, true, "http://0.0.0.0:5173/") ==
          std::string(kDefaultCsp));
    CHECK(select_content_security_policy(kDefaultCsp, false, "http://127.0.0.1:5173/") ==
          std::string(kDefaultCsp));
    CHECK(select_content_security_policy(kDefaultCsp, false, "app://localhost/index.html") ==
          std::string(kDefaultCsp));
    CHECK(select_content_security_policy("", true, "http://127.0.0.1:5173/").empty());

    // 放宽策略必须仍然禁止对象嵌入，且不得出现 0.0.0.0。
    CHECK(contains(kDevLoopbackCsp, "object-src 'none'"));
    CHECK(contains(kDevLoopbackCsp, "ws://127.0.0.1:*"));
    CHECK(!contains(kDevLoopbackCsp, "0.0.0.0"));
    CHECK(!contains(kDefaultCsp, "127.0.0.1"));

    // 外部 connect-src 白名单：只接受精确 http/https origin。
    using fns::kernel::append_connect_origins;
    using fns::kernel::normalize_connect_origin;

    CHECK(normalize_connect_origin("https://api.example.com") == "https://api.example.com");
    CHECK(normalize_connect_origin("HTTPS://API.Example.COM:8443/") ==
          "https://api.example.com:8443");
    CHECK(normalize_connect_origin("http://127.0.0.1:8080") == "http://127.0.0.1:8080");
    CHECK(!normalize_connect_origin("").has_value());
    CHECK(!normalize_connect_origin("https://").has_value());
    CHECK(!normalize_connect_origin("ftp://example.com").has_value());
    CHECK(!normalize_connect_origin("https://user@example.com").has_value());
    CHECK(!normalize_connect_origin("https://example.com/path").has_value());
    CHECK(!normalize_connect_origin("https://*.example.com").has_value());
    CHECK(!normalize_connect_origin("https://example.com:0").has_value());
    CHECK(!normalize_connect_origin("https://example.com:70000").has_value());
    CHECK(!normalize_connect_origin("data:text/html").has_value());
    CHECK(!normalize_connect_origin("https://[::1]:8443").has_value());

    // 默认严格策略：不传白名单时保持不变。
    CHECK(append_connect_origins(kDefaultCsp, {}) == std::string(kDefaultCsp));
    // 关闭 CSP 时保持关闭。
    CHECK(append_connect_origins("", {"https://api.example.com"}).empty());

    const std::string with_updates =
        append_connect_origins(kDefaultCsp, {"https://api.example.com"});
    CHECK(contains(with_updates, "connect-src 'self' https://api.example.com"));
    CHECK(contains(with_updates, "object-src 'none'"));
    CHECK(contains(with_updates, "default-src 'self'"));

    // 重复与非法项被忽略，只注入一次。
    const std::string dedup = append_connect_origins(
        kDefaultCsp,
        {"https://api.example.com", "HTTPS://API.EXAMPLE.COM/", "*", "https://a.example.com/path"});
    CHECK(count_of(dedup, "api.example.com") == 1);

    // 自定义策略没有 connect-src 时补一条。
    const std::string added =
        append_connect_origins("default-src 'self'", {"https://api.example.com"});
    CHECK(contains(added, "connect-src https://api.example.com"));
    CHECK(contains(added, "default-src 'self'"));

    // 开发策略同样可以叠加白名单，且保留回环 HMR 源。
    const std::string dev_with_updates =
        append_connect_origins(kDevLoopbackCsp, {"https://api.example.com"});
    CHECK(contains(dev_with_updates, "https://api.example.com"));
    CHECK(contains(dev_with_updates, "ws://127.0.0.1:*"));

    std::printf("csp_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
