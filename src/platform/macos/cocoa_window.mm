// CocoaWindow / FnsWindowDelegate 实现（从 cocoa_platform.mm 拆出以控制单文件行数）。
#include "cocoa_window.h"

#include <Cocoa/Cocoa.h>
#include <WebKit/WebKit.h>

#include <cmath>
#include <utility>

#include "cocoa_text.h"
#include "fns/kernel/platform.h"

@implementation FnsWindowDelegate

- (BOOL)windowShouldClose:(NSWindow*)window {
    (void)window;
    if (self.force_close) {
        self.force_close = NO;
        return YES;
    }
    if (self.intercept && self.on_close_request != nil) {
        self.on_close_request();
        return NO;
    }
    return YES;
}

- (void)windowDidBecomeKey:(NSWindow*)window {
    (void)window;
    if (self.on_focus != nil) {
        self.on_focus();
    }
}

- (void)windowWillClose:(NSNotification*)notification {
    (void)notification;
    if (self.on_closed != nil) {
        // 恰触发一次：先摘除再调用，Runtime 析构槽位时的二次 close 不再回调。
        void (^block)(void) = self.on_closed;
        self.on_closed = nil;
        block();
    }
}

@end

namespace fns::kernel {

// 构造：接管 NSWindow 关闭所有权。
CocoaWindow::CocoaWindow(NSWindow* window) : window_(window) {
    window_.releasedWhenClosed = NO;
    // 创建即装窗口 delegate：默认不拦截（windowShouldClose 返回 YES），
    // set_close_request_handler 复用同一实例；同时 windowWillClose 是
    // 「最后窗口关闭」检查的观测点（见 FnsAppDelegate 文档）。
    delegate_ = [FnsWindowDelegate new];
    window_.delegate = delegate_;
}

// 程序化 close：拦截 armed 时置 force 标志绕过 windowShouldClose，
// 否则确认关闭会再次被悬置成死循环。
CocoaWindow::~CocoaWindow() {
    if (delegate_ != nil) {
        delegate_.force_close = YES;
        delegate_.on_close_request = nil;
        // 析构内的 close 不得再触发 Runtime 槽位回调（此时槽位正在销毁）。
        delegate_.on_closed = nil;
    }
    [window_ close];
    [window_ close];
}

void CocoaWindow::show() {
    [window_ makeKeyAndOrderFront:nil];
    open_ = true;
}

void CocoaWindow::hide() { [window_ orderOut:nil]; }

void CocoaWindow::close() {
    if (delegate_ != nil && delegate_.intercept) {
        delegate_.force_close = YES;
    }
    [window_ close];
    open_ = false;
}

void CocoaWindow::set_close_request_handler(std::function<void()> handler) {
    if (handler) {
        delegate_.intercept = YES;
        delegate_.on_close_request = ^{
          handler();
        };
    } else {
        delegate_.intercept = NO;
        delegate_.on_close_request = nil;
    }
}

void CocoaWindow::set_focus_handler(std::function<void()> handler) {
    if (handler) {
        delegate_.on_focus = ^{
          handler();
        };
    } else {
        delegate_.on_focus = nil;
    }
}

// 真实关闭回调：红点直接关闭不经过 close()，open_ 会失真；这里同步
// 翻位并转交 Runtime 做槽位失效。
void CocoaWindow::set_closed_handler(std::function<void()> handler) {
    closed_handler_ = std::move(handler);
    delegate_.on_closed = ^{
      this->handle_native_close();
    };
}

void CocoaWindow::handle_native_close() {
    open_ = false;
    if (closed_handler_) {
        closed_handler_();
    }
}

bool CocoaWindow::is_open() const { return open_; }

void CocoaWindow::set_title(std::string_view title) { window_.title = cocoa_detail::to_ns(title); }

// NSWindow 遵循 NSAccessibility：直接写入 accessible label，屏幕阅读器优先朗读。
Status CocoaWindow::set_accessible_name(std::string_view name) {
    if (name.empty()) {
        return Status::InvalidArgument;
    }
    @autoreleasepool {
        [window_ setAccessibilityLabel:cocoa_detail::to_ns(name)];
    }
    return Status::Ok;
}

// 窗口角色固定为 window；对话框/警告框通过子角色表达。
Status CocoaWindow::set_accessible_role(AccessibleRole role) {
    @autoreleasepool {
        switch (role) {
            case AccessibleRole::Window:
                [window_ setAccessibilitySubrole:NSAccessibilityStandardWindowSubrole];
                return Status::Ok;
            case AccessibleRole::Dialog:
                [window_ setAccessibilitySubrole:NSAccessibilityDialogSubrole];
                return Status::Ok;
            case AccessibleRole::Alert:
                [window_ setAccessibilitySubrole:NSAccessibilitySystemDialogSubrole];
                return Status::Ok;
            case AccessibleRole::Application:
                break;
        }
    }
    return Status::NotSupported;
}

Extent CocoaWindow::client_size() const {
    NSView* content = window_.contentView;
    if (content == nil) {
        return {};
    }
    const NSRect bounds = content.bounds;
    return Extent{static_cast<int>(bounds.size.width), static_cast<int>(bounds.size.height)};
}

void CocoaWindow::focus() {
    [NSApp activateIgnoringOtherApps:YES];
    [window_ makeKeyAndOrderFront:nil];
    open_ = true;
}

namespace {

// 主屏顶边的 AppKit y（首屏 frame 高度；screens 首项＝含菜单栏的主屏）。
CGFloat primary_top_y() {
    const NSRect primary = NSScreen.screens.firstObject.frame;
    return primary.size.height;
}

// 所在屏（fallback：主屏）；用于取目标屏 scale 与 zoomed 判据。
NSScreen* screen_for_frame(NSRect frame) {
    const NSPoint center{frame.origin.x + frame.size.width / 2,
                         frame.origin.y + frame.size.height / 2};
    for (NSScreen* screen in NSScreen.screens) {
        if (NSPointInRect(center, screen.frame)) {
            return screen;
        }
    }
    return NSScreen.screens.firstObject;
}

// NSWindow 没有公开的 zoomed 态；如实采用几何判据：外框与所在屏 frame 或
// visibleFrame 重合即视为最大化（绿钮全屏属 presentationOptions 另一语义，
// 不在本 WP 范围）。
bool window_is_zoomed(NSWindow* window) {
    const NSRect frame = window.frame;
    const NSScreen* screen = screen_for_frame(frame);
    if (screen == nil) {
        return false;
    }
    return NSEqualRects(frame, screen.frame) || NSEqualRects(frame, screen.visibleFrame);
}

int px_round(CGFloat points, CGFloat scale) { return static_cast<int>(std::lround(points * scale)); }

}  // namespace

WindowState CocoaWindow::get_state() const {
    WindowState state;
    if (window_ == nil) {
        return state;
    }
    @autoreleasepool {
        const CGFloat scale =
            window_.backingScaleFactor > 0 ? window_.backingScaleFactor : static_cast<CGFloat>(1);
        const NSRect frame = window_.frame;
        const NSRect content = [window_ contentRectForFrameRect:frame];
        // AppKit（左下、y 上）→ 框架契约（主屏左上、y 下），物理像素。
        state.x = px_round(frame.origin.x, scale);
        state.y = px_round(primary_top_y() - (frame.origin.y + frame.size.height), scale);
        state.width = px_round(content.size.width, scale);
        state.height = px_round(content.size.height, scale);
        state.maximized = window_is_zoomed(window_);
    }
    return state;
}

// 两段近似：先用当前窗口 scale 把 px 试探换算成 pt、定位目标屏，再按目标
// 屏 scale 精确反推（Retina 档位只有 1/2，误差有限；跨不同 scale 屏移动后
// AppKit 会随 backing 更新重投影）。最大化＝先落还原矩形再 zoom:（zoom 以
// 当前 frame 为还原位，与 get_state 的还原态口径对称）。
bool CocoaWindow::apply_state_raw(const WindowState& state) {
    if (window_ == nil || state.width <= 0 || state.height <= 0) {
        return false;
    }
    @autoreleasepool {
        const CGFloat cur_scale = window_.backingScaleFactor > 0
                                      ? window_.backingScaleFactor
                                      : static_cast<CGFloat>(1);
        const CGFloat top = primary_top_y();
        NSPoint probe{state.x / cur_scale, top - state.y / cur_scale};
        NSScreen* target = nil;
        for (NSScreen* screen in NSScreen.screens) {
            if (NSPointInRect(probe, screen.frame)) {
                target = screen;
                break;
            }
        }
        if (target == nil) {
            // 落点不在任何屏（理论上 clamp 已拦下）：按当前屏换算兜底。
            target = screen_for_frame(window_.frame);
        }
        const CGFloat scale =
            target != nil && target.backingScaleFactor > 0
                ? target.backingScaleFactor
                : (window_.backingScaleFactor > 0 ? window_.backingScaleFactor : (CGFloat)1);
        const NSRect content{{0, 0}, {state.width / scale, state.height / scale}};
        NSRect frame = [window_ frameRectForContentRect:content];
        frame.origin.x = state.x / scale;
        frame.origin.y = top - (state.y / scale) - frame.size.height;
        const bool was_zoomed = window_is_zoomed(window_);
        if (was_zoomed && !state.maximized) {
            // zoom 态下直接 setFrame 会被系统按全屏插值：先 zoom 回还原态。
            [window_ zoom:nil];
        }
        [window_ setFrame:frame display:NO];
        if (state.maximized) {
            if (!window_is_zoomed(window_)) {
                [window_ zoom:nil];
            }
        }
        [window_ display];
    }
    return true;
}

// 无边框 WP4：JS mousedown 兜底拖拽——performWindowDragWithEvent 取当前
// NSEvent（命令在 UI 线程执行，exec_on=Main 保证事件上下文存在）。非 UI
// 线程或无当前事件时如实 Failed，不假装拖动。
Status CocoaWindow::start_drag() {
    if (window_ == nil) {
        return Status::Failed;
    }
    @autoreleasepool {
        NSEvent* event = [NSApp currentEvent];
        if (event == nil) {
            return Status::Failed;
        }
        [window_ performWindowDragWithEvent:event];
    }
    return Status::Ok;
}

// zoom＝绿钮语义（与 get_state 的 window_is_zoomed 判据对称）：非最大化时
// zoom 即最大化，已最大化时保持幂等成功。
Status CocoaWindow::maximize() {
    if (window_ == nil) {
        return Status::Failed;
    }
    if (!window_is_zoomed(window_)) {
        [window_ zoom:nil];
    }
    return Status::Ok;
}

Status CocoaWindow::unmaximize() {
    if (window_ == nil) {
        return Status::Failed;
    }
    if (window_is_zoomed(window_)) {
        [window_ zoom:nil];
    }
    return Status::Ok;
}

bool CocoaWindow::set_parent(Window* parent) {
    if (parent == nullptr) {
        if (parent_ != nil) {
            [parent_ removeChildWindow:window_];
            parent_ = nil;
        }
        return true;
    }
    auto* other = dynamic_cast<CocoaWindow*>(parent);
    if (other == nullptr || other->handle() == nil) {
        return false;
    }
    [other->handle() addChildWindow:window_ ordered:NSWindowAbove];
    parent_ = other->handle();
    return true;
}

bool CocoaWindow::set_modal(bool modal) {
    if (parent_ == nil) {
        return false;
    }
    @autoreleasepool {
        if (modal) {
            if (window_.visible) {
                [window_ orderOut:nil];
            }
            [parent_ beginSheet:window_
                completionHandler:^(NSModalResponse response) {
                  (void)response;
                }];
        } else {
            [parent_ endSheet:window_ returnCode:NSModalResponseCancel];
            [window_ orderOut:nil];
        }
    }
    return true;
}

}  // namespace fns::kernel
