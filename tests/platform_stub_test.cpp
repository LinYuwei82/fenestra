#include <iostream>
#include <memory>
#include <string_view>

#include "fns/kernel/platform.h"

namespace {

bool check_win32_real() {
    const auto platform = fns::kernel::make_win32_platform();
    if (!platform) {
        return false;
    }
    const auto info = platform->info();
    return info.name == "win32" && info.webview == "webview2" && info.supported;
}

bool check_stub(const std::unique_ptr<fns::kernel::Platform>& platform, std::string_view name,
                std::string_view webview) {
    if (!platform) {
        return false;
    }
    const auto info = platform->info();
    if (info.name != name || info.webview != webview || info.supported) {
        return false;
    }
    auto window = platform->create_window({});
    if (window.has_value() || window.error() != fns::kernel::Status::NotSupported) {
        return false;
    }
    return true;
}

}  // namespace

int main() {
    using fns::kernel::make_cocoa_platform;
    using fns::kernel::make_null_platform;
    using fns::kernel::make_x11_platform;

    // Win32 自里程碑 1 起为真实后端：只校验元信息，窗口创建由 runtime 测试与 hello_window 覆盖。
    bool ok = check_win32_real();
    ok = check_stub(make_cocoa_platform(), "cocoa", "wkwebview") && ok;
    ok = check_stub(make_x11_platform(), "x11", "webkitgtk") && ok;

    auto null_platform = make_null_platform();
    if (!null_platform || !null_platform->info().supported) {
        ok = false;
    } else {
        auto window = null_platform->create_window({});
        if (!window.has_value()) {
            ok = false;
        } else {
            auto webview = null_platform->create_webview(**window);
            if (!webview.has_value() || !(*webview)->load_html("<html></html>")) {
                ok = false;
            }
        }
    }

    std::cout << (ok ? "platform_stub_test: ALL PASS" : "platform_stub_test: FAIL") << '\n';
    return ok ? 0 : 1;
}
