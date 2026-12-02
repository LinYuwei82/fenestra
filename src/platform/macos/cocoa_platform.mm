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

#include "../webview_accessibility.h"
#include "../webview_csp.h"
#include "cocoa_deeplink.h"
#include "cocoa_delegates.h"
#include "cocoa_dialog.h"
#include "cocoa_system.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/url_policy.h"

// WKWebView 子类：接管拖放结束事件，读取被拖文件真实路径后再交回 WebKit，
// 从而不破坏页面自身的 HTML5 拖放行为。
@interface FnsDragWebView : WKWebView
@property(nonatomic, copy) void (^on_files_dropped)(NSArray<NSString*>*);
@end

@implementation FnsDragWebView

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    if (self.on_files_dropped != nil) {
        NSPasteboard* pasteboard = sender.draggingPasteboard;
        NSArray<NSURL*>* urls = [pasteboard
            readObjectsForClasses:@[ NSURL.class ]
                          options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
        NSMutableArray<NSString*>* paths = [NSMutableArray array];
        for (NSURL* url in urls) {
            if (url.isFileURL && url.path.length > 0) {
                [paths addObject:url.path];
            }
        }
        if (paths.count > 0) {
            self.on_files_dropped(paths);
        }
    }
    return [super performDragOperation:sender];
}

@end

namespace fns::kernel {
namespace {

// cocoa_text.h 的文本辅助位于全局 cocoa_detail；显式 using 声明避免与
// fns::kernel::cocoa_detail 同名，也避免 ObjC 消息参数里出现前导 ::。
using ::cocoa_detail::js_string_literal;
using ::cocoa_detail::to_ns;
using ::cocoa_detail::to_utf8;

class CocoaWindow final : public Window {   public:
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
};

namespace {

// JS 结果转 JSON 文本：NSNull / nil 统一为 null，不可序列化的值也退回 null。
std::string json_text(id value) {
    if (value == nil || [value isKindOfClass:[NSNull class]]) {
        return "null";
    }
    NSError* error = nil;
    NSData* data = [NSJSONSerialization dataWithJSONObject:value
                                                   options:NSJSONWritingFragmentsAllowed
                                                     error:&error];
    if (data == nil) {
        return "null";
    }
    return std::string(static_cast<const char*>(data.bytes), data.length);
}

}  // namespace

class CocoaWebView final : public detail::WebViewAccessibilityBase {
   public:
    explicit CocoaWebView(NSWindow* window) {
        WKWebViewConfiguration* config = [[WKWebViewConfiguration alloc] init];
        asset_handler_ = [[FnsAssetHandler alloc] init];
        message_handler_ = [[FnsMessageHandler alloc] init];
        navigation_delegate_ = [[FnsNavigationDelegate alloc] init];

        [config setURLSchemeHandler:asset_handler_ forURLScheme:@"app"];
        [config.userContentController addScriptMessageHandler:message_handler_ name:@"fns"];

        // CSP 违规采集：文档创建时注入 securitypolicyviolation 监听，违规经
        // 专用 fnsDiag 通道回传（webview_csp.h）。
        diag_handler_ = [[FnsMessageHandler alloc] init];
        [config.userContentController addScriptMessageHandler:diag_handler_ name:@"fnsDiag"];
        WKUserScript* csp_script =
            [[WKUserScript alloc] initWithSource:to_ns(detail::kCspViolationScript)
                                   injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                forMainFrameOnly:YES];
        [config.userContentController addUserScript:csp_script];

        webview_ = [[FnsDragWebView alloc] initWithFrame:window.contentView.bounds
                                           configuration:config];
        webview_.navigationDelegate = navigation_delegate_;
        [window.contentView addSubview:webview_];

        message_handler_.on_message = ^(NSString* text) {
          if (message_cb_) {
              message_cb_(to_utf8(text));
          }
        };
        diag_handler_.on_message = ^(NSString* text) {
          detail::try_report_csp_violation(to_utf8(text), diagnostic_cb_);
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
        diag_handler_.on_message = nil;
        navigation_delegate_.on_finish = nil;
        navigation_delegate_.on_crash = nil;
        ((FnsDragWebView*)webview_).on_files_dropped = nil;
        [webview_.configuration.userContentController removeScriptMessageHandlerForName:@"fnsDiag"];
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

    bool eval_with_result(std::string_view script, EvalCallback callback) override {
        if (webview_ == nil || !callback) {
            return false;
        }
        @autoreleasepool {
            NSString* source = to_ns(script);
            EvalCallback retained = std::move(callback);
            if (@available(macOS 11.0, *)) {
                // callAsyncJavaScript 的函数体按 async 语义执行，会等待 Promise 兑现。
                NSString* body = [NSString stringWithFormat:@"return await (%@);", source];
                [webview_ callAsyncJavaScript:body
                                    arguments:@{}
                                      inFrame:nil
                               inContentWorld:WKContentWorld.pageWorld
                            completionHandler:^(id result, NSError* error) {
                              EvalResult value;
                              if (error != nil) {
                                  value.ok = false;
                                  value.error = to_utf8(error.localizedDescription);
                              } else {
                                  value.ok = true;
                                  value.value = json_text(result);
                              }
                              retained(value);
                            }];
                return true;
            }
            [webview_ evaluateJavaScript:source
                       completionHandler:^(id result, NSError* error) {
                         EvalResult value;
                         if (error != nil) {
                             value.ok = false;
                             value.error = to_utf8(error.localizedDescription);
                         } else {
                             value.ok = true;
                             value.value = json_text(result);
                         }
                         retained(value);
                       }];
            return true;
        }
    }

    bool export_pdf(std::string_view path, PdfExportCallback callback) override {
        if (webview_ == nil || path.empty()) {
            return false;
        }
        @autoreleasepool {
            if (@available(macOS 11.0, *)) {
                NSString* target = to_ns(path);
                PdfExportCallback retained = std::move(callback);
                [webview_ createPDFWithConfiguration:nil
                                   completionHandler:^(NSData* data, NSError* error) {
                                     PdfExportResult result;
                                     if (error != nil || data == nil) {
                                         result.ok = false;
                                         result.error = error != nil
                                                            ? to_utf8(error.localizedDescription)
                                                            : std::string("pdf_empty");
                                     } else if ([data writeToFile:target atomically:YES] == NO) {
                                         result.ok = false;
                                         result.error = "write_failed";
                                     } else {
                                         result.ok = true;
                                     }
                                     if (retained) {
                                         retained(result);
                                     }
                                   }];
                return true;
            }
            return false;
        }
    }

    Status set_file_drop_handler(FileDropCallback callback) override {
        if (webview_ == nil) {
            return Status::Failed;
        }
        drop_cb_ = std::move(callback);
        FnsDragWebView* view = (FnsDragWebView*)webview_;
        if (!drop_cb_) {
            view.on_files_dropped = nil;
            return Status::Ok;
        }
        view.on_files_dropped = ^(NSArray<NSString*>* paths) {
          if (!drop_cb_) {
              return;
          }
          std::vector<std::string> result;
          result.reserve(paths.count);
          for (NSString* path in paths) {
              result.push_back(to_utf8(path));
          }
          drop_cb_(std::move(result));
        };
        return Status::Ok;
    }

    Status perform_standard_edit(StandardEditCommand command) override {
        SEL selector = nullptr;
        switch (command) {
            case StandardEditCommand::Undo:
                selector = @selector(undo:);
                break;
            case StandardEditCommand::Redo:
                selector = @selector(redo:);
                break;
            case StandardEditCommand::Cut:
                selector = @selector(cut:);
                break;
            case StandardEditCommand::Copy:
                selector = @selector(copy:);
                break;
            case StandardEditCommand::Paste:
                selector = @selector(paste:);
                break;
            case StandardEditCommand::Delete:
                selector = @selector(delete:);
                break;
            case StandardEditCommand::SelectAll:
                selector = @selector(selectAll:);
                break;
            case StandardEditCommand::None:
                return Status::InvalidArgument;
        }
        @autoreleasepool {
            // 交给响应链：WKWebView 内的编辑器会接收标准编辑 selector。
            return [NSApp sendAction:selector to:nil from:nil] ? Status::Ok : Status::Failed;
        }
    }

    void resize(int width, int height) override {
        webview_.frame = NSMakeRect(0, 0, width, height);
    }

    void on_navigation_completed(NavigationCallback callback) override {
        nav_cb_ = std::move(callback);
    }

    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }

    void on_crashed(CrashCallback callback) override { crash_cb_ = std::move(callback); }

    void on_diagnostic(DiagnosticSink callback) override {
        diagnostic_cb_ = std::move(callback);
        // ObjC 委托持有 sink 拷贝：注册发生在首次导航前，回填时机足够早。
        asset_handler_->diag = diagnostic_cb_;
        navigation_delegate_->diag = diagnostic_cb_;
    }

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
    FnsMessageHandler* diag_handler_;
    FnsNavigationDelegate* navigation_delegate_;
    WKWebView* webview_;
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
    CrashCallback crash_cb_;
    DiagnosticSink diagnostic_cb_;
    FileDropCallback drop_cb_;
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
