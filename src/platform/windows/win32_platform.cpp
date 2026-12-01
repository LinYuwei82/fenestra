#include "../stub_platform.h"

namespace fns::kernel {

// TODO(milestone-1): 接入 Win32 窗口与消息循环。
// TODO(milestone-2): 接入 WebView2（ICoreWebView2）后端。
std::unique_ptr<Platform> make_win32_platform() {
    return std::make_unique<detail::StubPlatform>("win32", "webview2");
}

}  // namespace fns::kernel
