// Cocoa / WKWebView 后端：NSWindow + WKWebView + app:// 协议 + messageHandlers.fns。
#include <ApplicationServices/ApplicationServices.h>
#include <Cocoa/Cocoa.h>
#include <CoreServices/CoreServices.h>
#include <WebKit/WebKit.h>
#include <dispatch/dispatch.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "cocoa_deeplink.h"
#include "cocoa_dialog.h"
#include "cocoa_system.h"
#include "cocoa_text.h"
#include "cocoa_webview.h"
#include "fns/kernel/platform.h"

// 窗口关闭拦截（狗粮 #19）：armed 时 windowShouldClose 悬置关闭并回调一次；
// force_close 放行程序化 close()，避免二次进入拦截造成无限悬置。
// ObjC 声明须在全局作用域；仅本翻译单元使用，随文件实现避免共享头里
// @implementation 重复链接。
@interface FnsWindowDelegate : NSObject <NSWindowDelegate>
@property(nonatomic) BOOL intercept;
@property(nonatomic) BOOL force_close;
@property(nonatomic, copy) void (^on_close_request)(void);
@end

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

@end

namespace fns::kernel {
namespace {

// cocoa_text.h 的文本辅助位于全局 cocoa_detail；显式 using 声明避免与
// fns::kernel::cocoa_detail 同名，也避免 ObjC 消息参数里出现前导 ::。
using ::cocoa_detail::to_ns;

class CocoaWindow final : public Window {
   public:
    explicit CocoaWindow(NSWindow* window) : window_(window) {}

    // 程序化 close：拦截 armed 时置 force 标志绕过 windowShouldClose，
    // 否则确认关闭会再次被悬置成死循环。
    ~CocoaWindow() override {
        if (delegate_ != nil) {
            delegate_.force_close = YES;
            delegate_.on_close_request = nil;
        }
        [window_ close];
    }

    void show() override {
        [window_ makeKeyAndOrderFront:nil];
        open_ = true;
    }

    void hide() override { [window_ orderOut:nil]; }

    void close() override {
        if (delegate_ != nil && delegate_.intercept) {
            delegate_.force_close = YES;
        }
        [window_ close];
        open_ = false;
    }

    // 关闭拦截：懒建 delegate；handler 为空表示解除拦截。
    void set_close_request_handler(std::function<void()> handler) override {
        if (delegate_ == nil) {
            delegate_ = [FnsWindowDelegate new];
            window_.delegate = delegate_;
        }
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

    bool is_open() const override { return open_; }

    void set_title(std::string_view title) override { window_.title = to_ns(title); }

    // NSWindow 遵循 NSAccessibility：直接写入 accessible label，屏幕阅读器优先朗读。
    Status set_accessible_name(std::string_view name) override {
        if (name.empty()) {
            return Status::InvalidArgument;
        }
        @autoreleasepool {
            [window_ setAccessibilityLabel:to_ns(name)];
        }
        return Status::Ok;
    }

    // 窗口角色固定为 window；对话框/警告框通过子角色表达。
    Status set_accessible_role(AccessibleRole role) override {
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

    Extent client_size() const override {
        NSView* content = window_.contentView;
        if (content == nil) {
            return {};
        }
        const NSRect bounds = content.bounds;
        return Extent{static_cast<int>(bounds.size.width), static_cast<int>(bounds.size.height)};
    }

    void focus() override {
        [NSApp activateIgnoringOtherApps:YES];
        [window_ makeKeyAndOrderFront:nil];
        open_ = true;
    }

    bool set_parent(Window* parent) override {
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

    // 使用 macOS 原生 sheet 呈现模态窗口。
    bool set_modal(bool modal) override {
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

    NSWindow* handle() const { return window_; }

   private:
    NSWindow* window_;
    __weak NSWindow* parent_ = nil;
    bool open_ = false;
    // 强引用保活：NSWindow.delegate 属性为 weak 赋值，仅靠它持有的话
    // delegate 会立即释放。无保留环（window_.delegate 是弱引用）。
    FnsWindowDelegate* delegate_ = nil;
};

class CocoaPlatform final : public Platform {
   public:
    CocoaPlatform() {
        @autoreleasepool {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        }
    }

    ~CocoaPlatform() override {
        cocoa_detail::uninstall_deep_link_target();
        cocoa_detail::uninstall_file_open_target();
    }

    PlatformInfo info() const override { return {"cocoa", "wkwebview", true}; }

    Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) override {
        @autoreleasepool {
            NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                      NSWindowStyleMaskMiniaturizable;
            if (options.resizable) {
                style |= NSWindowStyleMaskResizable;
            }
            NSWindow* window = [[NSWindow alloc]
                initWithContentRect:NSMakeRect(0, 0, options.width, options.height)
                          styleMask:style
                            backing:NSBackingStoreBuffered
                              defer:NO];
            if (window == nil) {
                return std::unexpected(Status::Failed);
            }
            window.title = to_ns(options.title);
            [window center];
            return std::make_unique<CocoaWindow>(window);
        }
    }

    Result<std::unique_ptr<WebView>> create_webview(Window& window) override {
        auto* cocoa_window = dynamic_cast<CocoaWindow*>(&window);
        if (cocoa_window == nullptr) {
            return std::unexpected(Status::InvalidArgument);
        }
        return std::make_unique<detail::CocoaWebView>(cocoa_window->handle());
    }

    int run() override {
        @autoreleasepool {
            [NSApp activateIgnoringOtherApps:YES];
            [NSApp run];
        }
        return 0;
    }

    void quit() override {
        [NSApp stop:nil];
        // stop 只在下一次事件循环检查时生效，投递空事件唤醒主循环。
        NSEvent* wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                           location:NSZeroPoint
                                      modifierFlags:0
                                          timestamp:0
                                       windowNumber:0
                                            context:nil
                                            subtype:0
                                              data1:0
                                              data2:0];
        [NSApp postEvent:wake atStart:YES];
    }

    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        dispatch_async(dispatch_get_main_queue(), ^{
          task();
        });
    }

    bool simulate_webview_crash(WebView& view) override {
        auto* cocoa_view = dynamic_cast<detail::CocoaWebView*>(&view);
        if (cocoa_view == nullptr) {
            return false;
        }
        const CrashCallback callback = cocoa_view->crash_callback();
        if (!callback) {
            return false;
        }
        callback();
        return true;
    }

    bool tray_supported() const override { return system_.tray_supported(); }
    bool tray_show(const TrayOptions& options) override { return system_.tray_show(options); }
    void tray_hide() override { system_.tray_hide(); }
    bool tray_set_tooltip(std::string_view tooltip) override {
        return system_.tray_set_tooltip(tooltip);
    }
    bool tray_set_menu(const Menu& menu) override { return system_.tray_set_menu(menu); }
    void tray_set_handlers(std::function<void()> activate,
                           std::function<void(std::string_view)> command) override {
        system_.tray_set_handlers(std::move(activate), std::move(command));
    }
    bool notify(const Notification& notification) override { return system_.notify(notification); }
    bool clipboard_set_text(std::string_view text) override {
        return system_.clipboard_set_text(text);
    }
    std::optional<std::string> clipboard_get_text() const override {
        return system_.clipboard_get_text();
    }
    bool clipboard_set_html(std::string_view html, std::string_view plain_text) override {
        return system_.clipboard_set_html(html, plain_text);
    }
    std::optional<std::string> clipboard_get_html() const override {
        return system_.clipboard_get_html();
    }
    bool clipboard_set_image_png(std::string_view png_bytes) override {
        return system_.clipboard_set_image_png(png_bytes);
    }
    std::optional<std::string> clipboard_get_image_png() const override {
        return system_.clipboard_get_image_png();
    }
    bool secret_write(const Secret& secret) override { return system_.secret_write(secret); }
    std::optional<std::string> secret_read(std::string_view service,
                                           std::string_view account) const override {
        return system_.secret_read(service, account);
    }
    bool secret_delete(std::string_view service, std::string_view account) override {
        return system_.secret_delete(service, account);
    }
    bool set_menu_bar(Window& window, const Menu& menu,
                      std::function<void(std::string_view)> command) override {
        auto* cocoa_window = dynamic_cast<CocoaWindow*>(&window);
        if (cocoa_window == nullptr) {
            return false;
        }
        return system_.set_menu_bar((__bridge void*)cocoa_window->handle(), menu,
                                    std::move(command));
    }

    AccessibilitySupport accessibility_support() const override {
        AccessibilitySupport support;
        support.screen_reader = true;
        support.focus_management = true;
        support.system_preferences = true;
        support.menu_accessible_names = true;
        support.tray_accessible_names = true;
        support.notification_accessible_names = true;
        return support;
    }

    // AppKit 提供高对比度/减少动画查询；VoiceOver 等辅助技术启用时 AXAPIEnabled 为真。
    AccessibilityPreferences accessibility_preferences() const override {
        AccessibilityPreferences preferences;
        preferences.supported = true;
        @autoreleasepool {
            NSWorkspace* workspace = [NSWorkspace sharedWorkspace];
            preferences.high_contrast = workspace.accessibilityDisplayShouldIncreaseContrast;
            preferences.reduce_motion = workspace.accessibilityDisplayShouldReduceMotion;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            preferences.screen_reader = AXAPIEnabled() != 0;
#pragma clang diagnostic pop
        }
        return preferences;
    }

    // macOS 的协议启动由 LaunchServices 以 AppleEvent 投递 URL，运行期可注册处理。
    Status install_deep_link_handler(std::string_view scheme,
                                     std::function<void(std::string_view)> handler) override {
        return cocoa_detail::install_deep_link_target(scheme, std::move(handler));
    }

    // Finder 双击 / open -a 的文档由 LaunchServices 以 kAEOpenDocuments 投递。
    Status install_file_open_handler(
        std::function<void(std::vector<std::string>)> handler) override {
        return cocoa_detail::install_file_open_target(std::move(handler));
    }

    bool dialog_supported() const override { return true; }
    bool show_file_dialog(Window& window, const FileDialogOptions& options,
                          FileDialogCallback callback) override {
        auto* cocoa_window = dynamic_cast<CocoaWindow*>(&window);
        if (cocoa_window == nullptr) {
            return false;
        }
        return cocoa_detail::show_file_dialog(cocoa_window->handle(), options, std::move(callback));
    }

   private:
    cocoa_detail::SystemIntegration system_;
};

}  // namespace

std::unique_ptr<Platform> make_cocoa_platform() { return std::make_unique<CocoaPlatform>(); }

}  // namespace fns::kernel
