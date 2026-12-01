#include "../stub_platform.h"

namespace fns::kernel {

// TODO(milestone-1): 接入 Cocoa NSWindow 与主事件循环。
// TODO(milestone-2): 接入 WKWebView 后端。
std::unique_ptr<Platform> make_cocoa_platform() {
    return std::make_unique<detail::StubPlatform>("cocoa", "wkwebview");
}

}  // namespace fns::kernel
