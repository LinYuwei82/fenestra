// Cocoa 无边框/透明建窗样式实现（契约见 cocoa_frameless_style.h）。
#import <Cocoa/Cocoa.h>

#include "cocoa_frameless_style.h"

namespace fns::kernel::cocoa_detail {

void apply_frameless_window(NSWindow* window, const WindowOptions& options) {
    if (!options.frameless) {
        return;  // 默认值＝不改任何属性（今日行为逐字节不变锚）。
    }
    // 设计 §3.4 字面 borderless 会丢 Cmd+W/窗口菜单键路由（NSWindow 无标题
    // 栏时标准键不进响应链），对既有 e2e 与用户习惯都是倒退；采 Tauri 同款
    // 「透明标题栏＋全尺寸内容」达成视觉无边框、保全部键路由——偏差已在
    // 交账说明。movableByWindowBackground 对 WKWebView 吞事件的区域无效，
    // 前端按住可拖元素须经 window.start_drag 兜底（实测待核口径）。
    window.styleMask = window.styleMask | NSWindowStyleMaskFullSizeContentView;
    window.titlebarAppearsTransparent = YES;
    window.titleVisibility = NSWindowTitleHidden;
    window.movableByWindowBackground = YES;
}

void apply_transparent_window(NSWindow* window) {
    window.opaque = NO;
    window.backgroundColor = [NSColor clearColor];
}

}  // namespace fns::kernel::cocoa_detail
