// Cocoa / WKWebView 后端：NSWindow + WKWebView + app:// 协议 + messageHandlers.fns。
#include <Cocoa/Cocoa.h>
#include <ApplicationServices/ApplicationServices.h>
#include <CoreServices/CoreServices.h>
#include <WebKit/WebKit.h>
#include <dispatch/dispatch.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/asset.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/url_policy.h"
#include "cocoa_delegates.h"
#include "cocoa_system.h"
#include "../webview_accessibility.h"

namespace {
// NSAppleEventManager 只支持 target/selector 形式，回调经文件级桥接转交。
std::function<void(std::string_view)>& fns_deep_link_callback() {
    static std::function<void(std::string_view)> callback;
    return callback;
}
}  // namespace

// 承接 kAEGetURL：系统把深链接作为 AppleEvent 投递给已运行的应用。
@interface FnsUrlEventTarget : NSObject
- (void)handleGetURL:(NSAppleEventDescriptor*)event
      withReplyEvent:(NSAppleEventDescriptor*)replyEvent;
@end

@implementation FnsUrlEventTarget
- (void)handleGetURL:(NSAppleEventDescriptor*)event
      withReplyEvent:(NSAppleEventDescriptor*)replyEvent {
    (void)replyEvent;
    NSAppleEventDescriptor* descriptor = [event paramDescriptorForKeyword:keyDirectObject];
    NSString* url = descriptor != nil ? [descriptor stringValue] : nil;
    if (url == nil) {
        return;
    }
    const char* utf8 = url.UTF8String;
    if (utf8 == nullptr) {
        return;
    }
    auto& callback = fns_deep_link_callback();
    if (callback) {
        callback(std::string_view(utf8));
    }
}
@end

namespace fns::kernel {
namespace {

// cocoa_text.h 的文本辅助位于全局 cocoa_detail；显式 using 声明避免与
// fns::kernel::cocoa_detail 同名，也避免 ObjC 消息参数里出现前导 ::。
using ::cocoa_detail::js_string_literal;
using ::cocoa_detail::to_ns;
using ::cocoa_detail::to_utf8;

class CocoaWindow final : public Window {
   public:
    explicit CocoaWindow(NSWindow* window) : window_(window) {}

    ~CocoaWindow() override { [window_ close]; }

    void show() override {
        [window_ makeKeyAndOrderFront:nil];
        open_ = true;
    }

    void hide() override { [window_ orderOut:nil]; }

    void close() override {
        [window_ close];
        open_ = false;
    }

    bool is_open() const override { return open_; }

    void set_title(std::string_view title) override {
        window_.title = to_ns(title);
    }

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
        return Extent{static_cast<int>(bounds.size.width),
                      static_cast<int>(bounds.size.height)};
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
};

class CocoaWebView final : public detail::WebViewAccessibilityBase {
   public:
    explicit CocoaWebView(NSWindow* window) {
        WKWebViewConfiguration* config = [[WKWebViewConfiguration alloc] init];
        asset_handler_ = [[FnsAssetHandler alloc] init];
        message_handler_ = [[FnsMessageHandler alloc] init];
        navigation_delegate_ = [[FnsNavigationDelegate alloc] init];

        [config setURLSchemeHandler:asset_handler_ forURLScheme:@"app"];
        [config.userContentController addScriptMessageHandler:message_handler_ name:@"fns"];

        webview_ = [[WKWebView alloc] initWithFrame:window.contentView.bounds
                                      configuration:config];
        webview_.navigationDelegate = navigation_delegate_;
        [window.contentView addSubview:webview_];

        message_handler_.on_message = ^(NSString* text) {
          if (message_cb_) {
              message_cb_(to_utf8(text));
          }
        };
        navigation_delegate_.on_finish = ^(BOOL success) {
          reapply_accessibility();
          if (nav_cb_) {
              nav_cb_(success != NO);
          }
        };
        navigation_delegate_.on_crash = ^{
          if (crash_cb_) {
              crash_cb_();
          }
        };
    }

    ~CocoaWebView() override {
        message_handler_.on_message = nil;
        navigation_delegate_.on_finish = nil;
        navigation_delegate_.on_crash = nil;
        [webview_.configuration.userContentController removeScriptMessageHandlerForName:@"fns"];
        [webview_ removeFromSuperview];
        webview_ = nil;
    }

    bool load_url(std::string_view url) override {
        NSURL* target = [NSURL URLWithString:to_ns(url)];
        if (target == nil) {
            return false;
        }
        [webview_ loadRequest:[NSURLRequest requestWithURL:target]];
        return true;
    }

    bool load_html(std::string_view html) override {
        [webview_ loadHTMLString:to_ns(html) baseURL:[NSURL URLWithString:@"app://localhost/"]];
        return true;
    }

    void eval(std::string_view script) override {
        [webview_ evaluateJavaScript:to_ns(script) completionHandler:nil];
    }

    void resize(int width, int height) override {
        webview_.frame = NSMakeRect(0, 0, width, height);
    }

    void on_navigation_completed(NavigationCallback callback) override {
        nav_cb_ = std::move(callback);
    }

    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }

    void on_crashed(CrashCallback callback) override { crash_cb_ = std::move(callback); }

    // 供平台层模拟渲染进程崩溃（诊断/测试），回调在 WebView 之外调用。
    CrashCallback crash_callback() const { return crash_cb_; }

    void post_text(std::string_view text) override {
        NSString* literal = js_string_literal(to_ns(text));
        NSString* script =
            [NSString stringWithFormat:@"window.__fns&&window.__fns._receive(%@);", literal];
        [webview_ evaluateJavaScript:script completionHandler:nil];
    }

    void set_asset_provider(const AssetProvider* provider) override {
        asset_handler_.provider = provider;
    }

   protected:
    // WKWebView 是 NSView，可直接设置 native accessible label。
    Status set_accessible_name(std::string_view name) override {
        if (name.empty()) {
            return Status::InvalidArgument;
        }
        @autoreleasepool {
            [webview_ setAccessibilityLabel:to_ns(name)];
        }
        return Status::Ok;
    }

    Status focus_webview_impl() override {
        if (webview_.window == nil) {
            return Status::Failed;
        }
        [webview_.window makeFirstResponder:webview_];
        return Status::Ok;
    }

   private:
    FnsAssetHandler* asset_handler_;
    FnsMessageHandler* message_handler_;
    FnsNavigationDelegate* navigation_delegate_;
    WKWebView* webview_;
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
    CrashCallback crash_cb_;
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
        if (url_target_ != nil) {
            [[NSAppleEventManager sharedAppleEventManager]
                removeEventHandlerForEventClass:kInternetEventClass
                                      andEventID:kAEGetURL];
            url_target_ = nil;
        }
        fns_deep_link_callback() = nullptr;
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
        return std::make_unique<CocoaWebView>(cocoa_window->handle());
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
        auto* cocoa_view = dynamic_cast<CocoaWebView*>(&view);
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
    bool notify(const Notification& notification) override {
        return system_.notify(notification);
    }
    bool clipboard_set_text(std::string_view text) override {
        return system_.clipboard_set_text(text);
    }
    std::optional<std::string> clipboard_get_text() const override {
        return system_.clipboard_get_text();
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
        if (scheme.empty() || !handler) {
            return Status::InvalidArgument;
        }
        const std::string prefix = std::string(scheme) + "://";
        fns_deep_link_callback() = [prefix, handler = std::move(handler)](std::string_view url) {
            if (url.size() < prefix.size()) {
                return;
            }
            for (std::size_t i = 0; i < prefix.size(); ++i) {
                const char left = url[i] >= 'A' && url[i] <= 'Z'
                                      ? static_cast<char>(url[i] - 'A' + 'a')
                                      : url[i];
                const char right = prefix[i] >= 'A' && prefix[i] <= 'Z'
                                       ? static_cast<char>(prefix[i] - 'A' + 'a')
                                       : prefix[i];
                if (left != right) {
                    return;
                }
            }
            handler(url);
        };
        @autoreleasepool {
            if (url_target_ == nil) {
                url_target_ = [[FnsUrlEventTarget alloc] init];
            }
            [[NSAppleEventManager sharedAppleEventManager]
                setEventHandler:url_target_
                    andSelector:@selector(handleGetURL:withReplyEvent:)
                  forEventClass:kInternetEventClass
                     andEventID:kAEGetURL];
        }
        return Status::Ok;
    }

   private:
    cocoa_detail::SystemIntegration system_;
    FnsUrlEventTarget* url_target_ = nil;
};

}  // namespace

std::unique_ptr<Platform> make_cocoa_platform() { return std::make_unique<CocoaPlatform>(); }

}  // namespace fns::kernel
