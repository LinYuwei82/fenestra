#pragma once

// Cocoa 无边框/透明建窗样式（#8 WP4）：从 cocoa_platform.mm 拆出以守 500 行
// 闸门（该文件现 482）。透明在 macOS 无合成前提——NSWindow 原生支持非 opaque
// 背景，无 Win 侧的 DWM 回落分档；拖动兜底归 CocoaWindow::start_drag。
#include <Cocoa/Cocoa.h>

#include "fns/kernel/window.h"

namespace fns::kernel::cocoa_detail {

// options.frameless＝「透明标题栏＋全尺寸内容」形态（Titled 基座保留关闭/
// 最小化与键路由，视觉无边框；不做 NSWindowStyleMaskBorderless——那会丢
// Cmd+W/窗口菜单路由，非本 WP 收益）。含 titlebarAppearsTransparent/隐藏标题/
// movableByWindowBackground 设置；WebView 吞事件时拖动归 start_drag 兜底。
// 非 frameless＝不改任何属性（今日行为逐字节不变锚）。
void apply_frameless_window(NSWindow* window, const WindowOptions& options);

// 透明窗落地：opaque=false ＋ 背景全清；页面未绘区透出桌面。false＝保持
// 默认不透明，行为与今日逐字节一致。
void apply_transparent_window(NSWindow* window);

}  // namespace fns::kernel::cocoa_detail
