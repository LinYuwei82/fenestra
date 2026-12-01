// Cocoa / WKWebView 后端：NSWindow + WKWebView + app:// 协议 + messageHandlers.fns。
#include <Cocoa/Cocoa.h>
#include <WebKit/WebKit.h>
#include <dispatch/dispatch.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/asset.h"
#include "fns/kernel/platform.h"
#include "cocoa_system.h"

namespace {

std::string to_utf8(NSString* text) {
    if (text == nil) {
        return {};
    }
    const char* raw = text.UTF8String;
    return raw == nullptr ? std::string{} : std::string(raw);
}

NSString* to_ns(std::string_view text) {
    return [[NSString alloc] initWithBytes:text.data()
                                    length:text.size()
                                  encoding:NSUTF8StringEncoding];
}

// 生成 JS 字符串字面量，供 evaluateJavaScript 注入下行消息。
NSString* js_string_literal(NSString* text) {
    NSMutableString* out = [NSMutableString stringWithString:@"\""];
    for (NSUInteger i = 0; i < text.length; ++i) {
        const unichar c = [text characterAtIndex:i];
        switch (c) {
            case '"':
                [out appendString:@"\\\""];
                break;
            case '\\':
                [out appendString:@"\\\\"];
                break;
            case '\n':
                [out appendString:@"\\n"];
                break;
            case '\r':
                [out appendString:@"\\r"];
                break;
            case '\t':
                [out appendString:@"\\t"];
                break;
            default:
                if (c < 0x20) {
                    [out appendFormat:@"\\u%04x", c];
                } else {
                    [out appendFormat:@"%C", c];
                }
                break;
        }
    }
    [out appendString:@"\""];
    return out;
}

}  // namespace

// app:// 协议处理器：把请求路径交给 AssetProvider，按扩展名回 Content-Type。
@interface FnsAssetHandler : NSObject <WKURLSchemeHandler>
@property(nonatomic, assign) const fns::kernel::AssetProvider* provider;
@end

@implementation FnsAssetHandler

- (void)webView:(WKWebView*)webView startURLSchemeTask:(id<WKURLSchemeTask>)task {
    (void)webView;
    NSURL* url = task.request.URL;
    const auto path = fns::kernel::asset_path_from_url(to_utf8(url.absoluteString));
    std::optional<std::string> content;
    if (path.has_value() && self.provider != nullptr) {
        content = self.provider->load(*path);
    }
    if (!content.has_value()) {
        NSData* body = [NSData dataWithBytes:"asset not found" length:15];
        NSHTTPURLResponse* response =
            [[NSHTTPURLResponse alloc] initWithURL:url
                                        statusCode:404
                                       HTTPVersion:@"HTTP/1.1"
                                      headerFields:@{@"Content-Type" : @"text/plain"}];
        [task didReceiveResponse:response];
        [task didReceiveData:body];
        [task didFinish];
        return;
    }

    NSData* body = [NSData dataWithBytes:content->data() length:content->size()];
    NSString* mime = to_ns(fns::kernel::mime_type_for(*path));
    NSHTTPURLResponse* response =
        [[NSHTTPURLResponse alloc] initWithURL:url
                                    statusCode:200
                                   HTTPVersion:@"HTTP/1.1"
                                  headerFields:@{@"Content-Type" : mime,
                                                 @"Cache-Control" : @"no-cache"}];
    [task didReceiveResponse:response];
    [task didReceiveData:body];
    [task didFinish];
}

- (void)webView:(WKWebView*)webView stopURLSchemeTask:(id<WKURLSchemeTask>)task {
    (void)webView;
    (void)task;
}

@end

// 前端消息（window.webkit.messageHandlers.fns）转交内核回调。
@interface FnsMessageHandler : NSObject <WKScriptMessageHandler>
@property(nonatomic, copy) void (^on_message)(NSString*);
@end

@implementation FnsMessageHandler

- (void)userContentController:(WKUserContentController*)controller
      didReceiveScriptMessage:(WKScriptMessage*)message {
    (void)controller;
    if (self.on_message == nil || ![message.body isKindOfClass:[NSString class]]) {
        return;
    }
    self.on_message((NSString*)message.body);
}

@end

// 导航完成与渲染进程崩溃回调。
@interface FnsNavigationDelegate : NSObject <WKNavigationDelegate>
@property(nonatomic, copy) void (^on_finish)(BOOL);
@property(nonatomic, copy) void (^on_crash)(void);
@end

@implementation FnsNavigationDelegate

- (void)webViewWebContentProcessDidTerminate:(WKWebView*)webView {
    (void)webView;
    if (self.on_crash != nil) {
        self.on_crash();
    }
}

- (void)webView:(WKWebView*)webView didFinishNavigation:(WKNavigation*)navigation {
    (void)webView;
    (void)navigation;
    if (self.on_finish != nil) {
        self.on_finish(YES);
    }
}

- (void)webView:(WKWebView*)webView
    didFailNavigation:(WKNavigation*)navigation
            withError:(NSError*)error {
    (void)webView;
    (void)navigation;
    (void)error;
    if (self.on_finish != nil) {
        self.on_finish(NO);
    }
}

- (void)webView:(WKWebView*)webView
    didFailProvisionalNavigation:(WKNavigation*)navigation
                       withError:(NSError*)error {
    (void)webView;
    (void)navigation;
    (void)error;
    if (self.on_finish != nil) {
        self.on_finish(NO);
    }
}

@end

namespace fns::kernel {
namespace {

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

    void set_title(std::string_view title) override { window_.title = to_ns(title); }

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

class CocoaWebView final : public WebView {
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

   private:
    cocoa_detail::SystemIntegration system_;
};

}  // namespace

std::unique_ptr<Platform> make_cocoa_platform() { return std::make_unique<CocoaPlatform>(); }

}  // namespace fns::kernel
