// 导航拦截策略：外链交给系统浏览器，应用内地址与回环开发地址留在应用内。
#include <cstdio>
#include <string_view>

#include "fns/kernel/url_policy.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

bool opens(std::string_view url) { return fns::kernel::should_open_in_system_browser(url); }

}  // namespace

int main() {
    // 外部站点与系统协议：交给系统浏览器。
    CHECK(opens("https://example.com"));
    CHECK(opens("https://example.com/path?q=1#frag"));
    CHECK(opens("http://example.com:8080/index.html"));
    CHECK(opens("HTTPS://Example.COM/"));
    CHECK(opens("mailto:someone@example.com"));
    CHECK(opens("tel:+8613800000000"));
    CHECK(opens("MAILTO:someone@example.com"));
    // 解析边界：带凭据、端口与形似回环的域名都应视为外部地址。
    CHECK(opens("https://user:pass@example.com:8443/x"));
    CHECK(opens("http://127.0.0.1.example.com/"));

    // 应用内协议与其他内部来源：留在应用内。
    CHECK(!opens(""));
    CHECK(!opens("app://localhost/index.html"));
    CHECK(!opens("app://localhost/xiaotu/"));
    CHECK(!opens("about:blank"));
    CHECK(!opens("data:text/html,<h1>hi</h1>"));
    CHECK(!opens("blob:app://localhost/1234"));
    CHECK(!opens("file:///tmp/page.html"));

    // 回环开发服务器（fns dev）：不劫持到系统浏览器。
    CHECK(!opens("http://127.0.0.1:5173/"));
    CHECK(!opens("http://localhost:5173/index.html"));
    CHECK(!opens("http://LOCALHOST:8080/"));
    CHECK(!opens("https://localhost:5173/"));
    CHECK(!opens("http://[::1]:5173/"));

    if (g_failures == 0) {
        std::printf("navigation_test: OK\n");
        return 0;
    }
    std::fprintf(stderr, "navigation_test: %d failure(s)\n", g_failures);
    return 1;
}
