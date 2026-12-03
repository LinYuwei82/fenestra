// CocoaWindow / FnsWindowDelegate 实现（从 cocoa_platform.mm 拆出以控制单文件行数）。
#include "cocoa_window.h"

#include <Cocoa/Cocoa.h>
#include <WebKit/WebKit.h>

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
