// Cocoa / WKWebView 后端：NSWindow + WKWebView + app:// 协议 + messageHandlers.fns。
#include <ApplicationServices/ApplicationServices.h>
#include <Cocoa/Cocoa.h>
#include <CoreServices/CoreServices.h>
#include <WebKit/WebKit.h>
#include <dispatch/dispatch.h>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "cocoa_app_terminate.h"
#include "cocoa_autostart.h"
#include "cocoa_deeplink.h"
#include "cocoa_dialog.h"
#include "cocoa_frameless_style.h"
#include "cocoa_hotkey.h"
#include "cocoa_quit_alert.h"
#include "cocoa_system.h"
#include "cocoa_text.h"
#include "cocoa_webview.h"
#include "cocoa_window.h"
#include "fns/kernel/platform.h"

namespace fns::kernel::cocoa_detail {
namespace {

// 退出拦截状态与具体 NSApplicationDelegate 实例解耦：文件打开事件会把
// NSApp.delegate 换成 FnsApplicationDelegate（cocoa_deeplink.mm），挂在
// FnsAppDelegate 实例上的状态会随之失效。块有意常驻（进程生命周期）。
bool g_quit_armed = false;
BOOL (^g_quit_handler)(void) = nil;
bool g_allow_next_terminate = false;

}  // namespace

void set_quit_request_handler(bool armed, BOOL (^handler)(void)) {
    g_quit_armed = armed;
    g_quit_handler = handler != nil ? [handler copy] : nil;
}

void allow_next_terminate() { g_allow_next_terminate = true; }

BOOL should_terminate_app() {
    if (g_allow_next_terminate) {
        g_allow_next_terminate = false;
        return YES;
    }
    if (g_quit_armed && g_quit_handler != nil) {
        return g_quit_handler();
    }
    return YES;
}

}  // namespace fns::kernel::cocoa_detail

// 应用级委托：最后一个窗口关闭后终止应用。**不依赖** NSApplication 的
// applicationShouldTerminateAfterLastWindowClosed 隐性查询——中文输入法
// 会向应用进程注入 TUINSWindow 等不可见辅助窗口（狗粮实测：主窗口关闭时
// NSApp.windows 仍含 2 个窗口，隐性查询永不触发，应用驻留 Dock）。改为
// 显式观测 NSWindowWillCloseNotification，下一个 runloop 检查是否仍有
// 可见的「真窗口」（排除输入法辅助窗口），没有则 terminate。
// 托盘常驻类应用可经 RuntimeConfig::exit_on_last_window_closed 关闭此语义。
@interface FnsAppDelegate : NSObject <NSApplicationDelegate>
@property(nonatomic) BOOL exit_on_last_window_closed;
@property(nonatomic, strong) id will_close_observer;
@end

@implementation FnsAppDelegate

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    (void)sender;
    // 兜底路径：无输入法辅助窗口干扰时 NSApp 会走这里。主路径是下面的
    // 显式检查；两者语义一致，先到先得（terminate 幂等）。
    if (!self.exit_on_last_window_closed) {
        return NO;
    }
    // 窗口关闭拦截已在 windowShouldClose 里完成确认，这里的终止不再重复
    // 询问；放行一次。
    fns::kernel::cocoa_detail::allow_next_terminate();
    return YES;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    (void)sender;
    return fns::kernel::cocoa_detail::should_terminate_app() ? NSTerminateNow : NSTerminateCancel;
}

// 可见且非输入法辅助窗口（TUINSWindow 前缀；Apple 私有注入类，无公开 API
// 区分，社区通行做法按前缀过滤）才计入「真窗口」。
static BOOL fns_has_real_visible_window(NSApplication* app) {
    for (NSWindow* w in app.windows) {
        if (!w.isVisible) {
            continue;
        }
        NSString* cls = NSStringFromClass([w class]);
        if ([cls hasPrefix:@"TUINS"] || [cls hasPrefix:@"TIInput"]) {
            continue;
        }
        return YES;
    }
    return NO;
}

- (void)install_will_close_observer {
    __weak FnsAppDelegate* weakSelf = self;
    NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
    self.will_close_observer =
        [nc addObserverForName:NSWindowWillCloseNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification* note) {
                      (void)note;
                      dispatch_async(dispatch_get_main_queue(), ^{
                        FnsAppDelegate* strongSelf = weakSelf;
                        if (strongSelf == nil || !strongSelf.exit_on_last_window_closed) {
                            return;
                        }
                        if (fns_has_real_visible_window([NSApplication sharedApplication])) {
                            return;
                        }
                        // 最后窗口已关闭：窗口关闭拦截已完成确认，这里直接放行
                        // 终止，不能再走一次应用退出确认（此时也没有页面可询问）。
                        fns::kernel::cocoa_detail::allow_next_terminate();
                        [[NSApplication sharedApplication] terminate:nil];
                      });
                    }];
}

@end

namespace fns::kernel::cocoa_detail {

using ::cocoa_detail::to_ns;

NSAlert* make_quit_alert(const ConfirmDialogOptions& options, bool with_save) {
    NSAlert* alert = [[NSAlert alloc] init];
    alert.alertStyle = NSAlertStyleWarning;
    alert.messageText = to_ns(options.title);
    if (!options.message.empty()) {
        alert.informativeText = to_ns(options.message);
    }
    if (with_save) {
        // 顺序固定为 保存 / 不保存 / 取消，runModal 分别返回 First/Second/Third。
        [alert addButtonWithTitle:to_ns(options.save_label.empty() ? "保存" : options.save_label)];
        [alert addButtonWithTitle:to_ns(options.confirm_label.empty() ? "不保存"
                                                                      : options.confirm_label)];
        [alert
            addButtonWithTitle:to_ns(options.cancel_label.empty() ? "取消" : options.cancel_label)];
    } else {
        [alert addButtonWithTitle:to_ns(options.confirm_label.empty() ? "确定"
                                                                      : options.confirm_label)];
        [alert
            addButtonWithTitle:to_ns(options.cancel_label.empty() ? "取消" : options.cancel_label)];
    }
    return alert;
}

}  // namespace fns::kernel::cocoa_detail

namespace fns::kernel {
namespace {

// cocoa_text.h 的文本辅助位于全局 cocoa_detail；显式 using 声明避免与
// fns::kernel::cocoa_detail 同名，也避免 ObjC 消息参数里出现前导 ::。
using ::cocoa_detail::to_ns;

class CocoaPlatform final : public Platform {
   public:
    CocoaPlatform() {
        @autoreleasepool {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            // 应用委托默认退出语义与 Platform 文档一致；配置经
            // set_exit_on_last_window_closed 覆盖。NSApp.delegate 是弱引用，
            // 此处强引用保活。
            app_delegate_ = [FnsAppDelegate new];
            app_delegate_.exit_on_last_window_closed = YES;
            [app_delegate_ install_will_close_observer];
            NSApp.delegate = app_delegate_;
        }
    }

    // 最后一个窗口关闭后是否退出应用；见 platform.h 文档。
    void set_exit_on_last_window_closed(bool exit) override {
        app_delegate_.exit_on_last_window_closed = exit ? YES : NO;
    }

    // 应用退出拦截：armed 时 Cmd+Q / 菜单退出经 applicationShouldTerminate
    // 悬置并回调；handler 为空解除拦截，恢复系统默认退出行为。
    // 状态放在 cocoa_detail 的进程级变量里：文件打开事件会替换 NSApp.delegate，
    // 挂在 delegate 实例上的状态会失效（见 cocoa_app_terminate.h）。
    void set_quit_request_handler(std::function<bool()> handler) override {
        if (handler) {
            cocoa_detail::set_quit_request_handler(true, ^BOOL {
              return handler() ? YES : NO;
            });
        } else {
            cocoa_detail::set_quit_request_handler(false, nil);
        }
    }

    // macOS 有应用级终止手势（Cmd+Q / 菜单退出 / Dock 退出），支持框架退出拦截。
    bool quit_guard_supported() const override { return true; }

    // 确认后重入终止：不能在本轮 applicationShouldTerminate 内同步调用 terminate，
    // 异步投递到下一轮主循环；提前置放行标志，避免再次询问。
    void request_app_terminate() override {
        dispatch_async(dispatch_get_main_queue(), ^{
          [NSApp terminate:nil];
        });
    }

    // 框架级退出确认框：模态 NSAlert，按钮顺序为「确认 / 取消」。
    // 在 applicationShouldTerminate 内同步 runModal 是既有 mote 真机验证过的路径。
    bool confirm_dialog(Window& window, const ConfirmDialogOptions& options) override {
        (void)window;
        @autoreleasepool {
            NSAlert* alert = cocoa_detail::make_quit_alert(options, false);
            return [alert runModal] == NSAlertFirstButtonReturn;
        }
    }

    // 三选一：保存 / 不保存 / 取消；只有显式选择「保存」才返回 Save。
    ConfirmDialogChoice confirm_save_dialog(Window& window,
                                            const ConfirmDialogOptions& options) override {
        (void)window;
        @autoreleasepool {
            NSAlert* alert = cocoa_detail::make_quit_alert(options, true);
            const NSModalResponse response = [alert runModal];
            if (response == NSAlertFirstButtonReturn) {
                return ConfirmDialogChoice::Save;
            }
            if (response == NSAlertSecondButtonReturn) {
                return ConfirmDialogChoice::Discard;
            }
            return ConfirmDialogChoice::Cancel;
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
            // WP4：frameless/transparent 默认 false＝两调用皆空操作（行为不变锚）。
            cocoa_detail::apply_frameless_window(window, options);
            if (options.transparent) {
                cocoa_detail::apply_transparent_window(window);
            }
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
        // 进入主循环的线程即 UI 线程（post 任务在主队列排空）。
        ui_thread_ = std::this_thread::get_id();
        if (quit_requested_) {
            return 0;  // #22：run 未起时 quit() 置旗，入口直返（win32/x11 同形态）。
        }
        @autoreleasepool {
            [NSApp activateIgnoringOtherApps:YES];
            [NSApp run];
        }
        return 0;
    }

    void quit() override {
        // #22 实测（docs/window-lifetime-quit.md §7）：run 已起时 stop/postEvent
        // 跨线程受得住＝无需转发层；run 未起时 stop: 对未启动 run loop 无持久
        // 状态（探针挂死实档），改走置旗，run() 入口直返。
        if (!ui_thread_.has_value()) {
            quit_requested_ = true;
            if (ui_thread_.has_value()) {  // 置旗窗口期 run() 刚起：补直投
                stop_and_wake();
            }
            return;
        }
        stop_and_wake();
    }

    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        dispatch_async(dispatch_get_main_queue(), ^{
          task();
        });
    }

    // run() 未启动的装配期按 UI 线程处理（保持单线程直调语义，见平台接口注释）。
    bool running_on_ui_thread() const override {
        return !ui_thread_.has_value() || std::this_thread::get_id() == *ui_thread_;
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

    // ---------- 全局快捷键（#8 WP1，实现见 cocoa_hotkey.mm）----------
    bool hotkey_supported() const override { return cocoa_detail::hotkey_supported(); }
    Status register_hotkey(std::string_view id, std::string_view combo,
                           std::function<void()> on_hit) override {
        return cocoa_detail::register_hotkey(id, combo, std::move(on_hit));
    }
    bool unregister_hotkey(std::string_view id) override {
        return cocoa_detail::unregister_hotkey(id);
    }

    // ---------- 开机自启（#8 WP2，实现见 cocoa_autostart.mm）----------
    // configure_autostart 不覆盖：SMAppService.mainApp 以 bundle 身份定位，
    // 无需应用标识注入。
    bool autostart_supported() const override { return cocoa_detail::autostart_supported(); }
    Status set_autostart(bool enable, std::string_view extra_args) override {
        return cocoa_detail::autostart_set(enable, extra_args);
    }
    std::optional<bool> autostart_enabled() const override {
        return cocoa_detail::autostart_enabled();
    }

   private:
    // [NSApp stop:] 只在下一次事件循环检查时生效，投递空事件唤醒主循环。
    void stop_and_wake() {
        [NSApp stop:nil];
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

    cocoa_detail::SystemIntegration system_;
    // run() 入口记录的主循环线程；空表示尚未进入 [NSApp run]。
    std::optional<std::thread::id> ui_thread_;
    // #22：run 未起时 quit() 的挂起退出旗（跨线程读写，置位后不清除）。
    std::atomic<bool> quit_requested_{false};
    // NSApp.delegate 为弱引用，此处强引用保活（无保留环）。
    FnsAppDelegate* app_delegate_ = nil;
};

}  // namespace

std::unique_ptr<Platform> make_cocoa_platform() { return std::make_unique<CocoaPlatform>(); }

}  // namespace fns::kernel
