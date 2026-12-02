#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

#include "fns/kernel/platform.h"

namespace {

#if defined(_WIN32) || defined(__APPLE__) || defined(FNS_X11_REAL)
bool check_supported(const std::unique_ptr<fns::kernel::Platform>& platform, std::string_view name,
                     std::string_view webview) {
    if (!platform) {
        return false;
    }
    const auto info = platform->info();
    return info.name == name && info.webview == webview && info.supported;
}
#else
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
#endif

}  // namespace

int main() {
    using fns::kernel::make_null_platform;

    // 只引用当前平台的后端工厂，其他平台库不参与编译与链接。
#if defined(_WIN32)
    // Windows：真实 Win32 + WebView2 后端；只校验元信息，不创建真实窗口。
    bool ok = check_supported(fns::kernel::make_win32_platform(), "win32", "webview2");
#elif defined(__APPLE__)
    // macOS：真实 Cocoa + WKWebView 后端；只校验元信息，不创建真实窗口。
    bool ok = check_supported(fns::kernel::make_cocoa_platform(), "cocoa", "wkwebview");
#elif defined(FNS_X11_REAL)
    // Linux：WebKitGTK 真实后端。
    bool ok = check_supported(fns::kernel::make_x11_platform(), "x11", "webkitgtk");
#else
    // Linux：未安装 webkit2gtk-4.1 时为占位后端。
    bool ok = check_stub(fns::kernel::make_x11_platform(), "x11", "webkitgtk");
#endif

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

    // 深链接运行期推送：macOS 走 AppleEvent，Windows/Linux 依赖新进程命令行并如实返回 NotSupported。
#if defined(_WIN32)
    auto deep_link_platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
    auto deep_link_platform = fns::kernel::make_cocoa_platform();
#else
    auto deep_link_platform = fns::kernel::make_x11_platform();
#endif
    const auto deep_status = deep_link_platform->install_deep_link_handler(
        "fenestra-test", [](std::string_view) {});
    const auto files_status = deep_link_platform->install_file_open_handler(
        [](std::vector<std::string>) {});
#if defined(__APPLE__)
    if (deep_status != fns::kernel::Status::Ok ||
        files_status != fns::kernel::Status::Ok) {
        ok = false;
    }
#else
    if (deep_status != fns::kernel::Status::NotSupported ||
        files_status != fns::kernel::Status::NotSupported) {
        ok = false;
    }
#endif

    std::cout << (ok ? "platform_stub_test: ALL PASS" : "platform_stub_test: FAIL") << '\n';
    return ok ? 0 : 1;
}
