#include "../stub_platform.h"

namespace fns::kernel {

// TODO(milestone-1): 接入 X11 窗口与事件循环。
// TODO(milestone-2): 接入 WebKitGTK 后端。
std::unique_ptr<Platform> make_x11_platform() {
    return std::make_unique<detail::StubPlatform>("x11", "webkitgtk");
}

}  // namespace fns::kernel
