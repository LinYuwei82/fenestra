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
    const std::string html = "<!doctype html><html><head><title>x</title></head><body></body></html>";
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

    std::printf("csp_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
