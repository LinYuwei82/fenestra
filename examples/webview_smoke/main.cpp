// 里程碑 2 e2e：真实 WebView 载入内联 HTML，导航完成后自动退出。
// 三平台构建；成功输出 webview_smoke: OK 并返回 0。
#include <cstdio>
#include <memory>
#include <string>

#include "../platform_factory.h"
#include "fns/kernel/runtime.h"

int main() {
    using fns::examples::make_host_platform;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;

    RuntimeConfig config;
    config.window.title = "Fenestra WebView Smoke";
    config.window.width = 900;
    config.window.height = 600;

    const std::string html =
        "<!doctype html><html><head><meta charset=\"utf-8\"><title>Fenestra</title></head>"
        "<body><h1>Fenestra WebView</h1></body></html>";

    Runtime runtime(config, make_host_platform());
    if (!runtime.initialize()) {
        std::fprintf(stderr, "webview_smoke: initialize failed\n");
        return 1;
    }

    auto* webview = runtime.webview();
    if (webview == nullptr) {
        std::fprintf(stderr, "webview_smoke: webview unavailable\n");
        return 2;
    }

    bool completed = false;
    bool success = false;
    webview->on_navigation_completed([&](bool ok) {
        completed = true;
        success = ok;
        runtime.quit();
    });

    // 先注册导航回调再加载，避免加载完成早于回调注册的竞态。
    if (!webview->load_html(html)) {
        std::fprintf(stderr, "webview_smoke: load_html failed\n");
        return 3;
    }

    runtime.run();

    if (completed && success) {
        std::printf("webview_smoke: OK\n");
        return 0;
    }
    std::printf("webview_smoke: FAIL\n");
    return 1;
}
