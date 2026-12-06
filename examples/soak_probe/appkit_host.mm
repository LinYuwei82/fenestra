// AppKit 后台化：仅在 macOS 宿主档编译（其余平台不会把这文件加入源集）。
#include "appkit_host.h"

#if defined(__APPLE__)
#import <AppKit/AppKit.h>

namespace fns::soak {

void configure_appkit_background() {
    @autoreleasepool {
        // accessory：不占 Dock、不进前台。Runtime 的 Cocoa 后端此时已建好
        // NSApplication 共享实例，这里只改激活策略，不影响窗口与事件回路。
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    }
}

}  // namespace fns::soak

#endif  // __APPLE__
