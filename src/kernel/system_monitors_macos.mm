// macOS 显示器枚举（物理像素 + 工作区）：work area＝NSScreen.visibleFrame
// （AppKit），且 WindowState 契约要求物理像素（#18 §4），原 CoreGraphics
// 分支给的是点（points）与全屏几何，一并迁入本 ObjC++ TU。CMake 在 APPLE
// 下把本文件并入 fns_kernel（见 CMakeLists APPLE 分支）。
//
// 坐标换算：AppKit 全局坐标＝主屏（首项，持有菜单栏）左下角原点、y 向上；
// 框架契约＝主屏左上角原点锚定、y 向下（与 Win32 虚拟桌面一致）。全部乘
// backingScaleFactor 取物理像素并四舍五入。
#include <algorithm>
#include <cmath>
#include <vector>

#import <AppKit/AppKit.h>

#include "fns/kernel/system.h"

namespace fns::kernel::macos_detail {

std::vector<MonitorInfo> list_monitors_native() {
    NSArray<NSScreen*>* screens = NSScreen.screens;
    if (screens.count == 0) {
        return {};
    }
    // 主屏顶边的 AppKit y（= 主屏 frame 高度）；所有屏统一按它翻折。
    const CGFloat primary_top = screens.firstObject.frame.size.height;
    std::vector<MonitorInfo> monitors;
    monitors.reserve(screens.count);
    for (NSUInteger i = 0; i < screens.count; ++i) {
        NSScreen* screen = screens[i];
        const CGFloat scale =
            screen.backingScaleFactor > 0 ? screen.backingScaleFactor : static_cast<CGFloat>(1);
        const NSRect frame = screen.frame;
        auto px = [scale](CGFloat value) {
            return static_cast<int>(std::lround(value * scale));
        };
        auto top_y = [primary_top, scale](CGFloat origin_y, CGFloat height) {
            return static_cast<int>(std::lround((primary_top - (origin_y + height)) * scale));
        };
        MonitorInfo info;
        info.x = px(frame.origin.x);
        info.y = top_y(frame.origin.y, frame.size.height);
        info.width = px(frame.size.width);
        info.height = px(frame.size.height);
        // AppKit 首屏即含菜单栏的主屏；主屏判定按数组序（与 CGMainDisplayID
        // 在镜像/扩展布局下的差异如实：以菜单栏屏为主，与 work area 语义一致）。
        info.primary = i == 0;
        // visibleFrame＝可放窗工作区（扣除菜单栏与常驻 Dock；Dock 自动隐藏
        // 时接近全屏，如实反映系统读数）。
        const NSRect visible = screen.visibleFrame;
        info.work_x = px(visible.origin.x);
        info.work_y = top_y(visible.origin.y, visible.size.height);
        info.work_width = px(visible.size.width);
        info.work_height = px(visible.size.height);
        monitors.push_back(info);
    }
    std::stable_partition(monitors.begin(), monitors.end(),
                          [](const MonitorInfo& monitor) { return monitor.primary; });
    return monitors;
}

}  // namespace fns::kernel::macos_detail
