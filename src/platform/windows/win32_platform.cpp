#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
// 统一走宽字符 Win32 API，避免 IDC_ARROW 等资源宏落到窄字符版本。
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
// objbase.h 定义 WebView2.h 依赖的 interface 宏；LEAN_AND_MEAN 的 windows.h
// 不带 ole2/objbase。本文件在 STL/platform 头之后经 webview2_environment.h
// 首次拉入 WebView2.h 时，environment.h 内置的 objbase 在 H255 实测未生效
// （全量 C2146），在此紧跟 windows.h 显式包含——与 win32_webview.h 同款先例。
#include <commctrl.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "fns/kernel/platform.h"
#include "webview2_environment.h"
#include "win32_accessibility.h"
#include "win32_autostart.h"
#include "win32_dpi.h"
#include "win32_hotkey.h"
#include "win32_system.h"
#include "win32_task_queue.h"
#include "win32_util.h"
#include "win32_webview.h"
#include "win32_window.h"

namespace fns::kernel {
namespace {

using detail::Win32WebView;
using win32_detail::create_top_level_window;
using win32_detail::register_window_class;
using win32_detail::Win32Window;

class Win32Platform final : public win32_detail::AccessibilityPlatformBase {
   public:
    // WebView2 要求 UI 线程以 STA 初始化；同一线程重复初始化会返回 RPC_E_CHANGED_MODE。
    Win32Platform() : com_hr_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {
        win32_detail::enable_dpi_awareness();
        tasks_.bind_thread();
    }
    ~Win32Platform() override {
        if (SUCCEEDED(com_hr_)) {
            CoUninitialize();
        }
    }
    PlatformInfo info() const override { return {"win32", "webview2", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) override {
        static const bool registered = register_window_class();
        if (!registered) {
            return std::unexpected(Status::Failed);
        }
        auto window = std::make_unique<Win32Window>();
        const HWND hwnd = create_top_level_window(options, *window);
        if (hwnd == nullptr) {
            return std::unexpected(Status::Failed);
        }
        window->attach(hwnd);
        window->set_session_end_handler(
            [this](const SessionEndInfo& info) { return handle_session_end(info); });
        // #21：登记存活窗，销毁回拨里做「末窗才退」判定（cocoa 同语义）。
        auto* raw = window.get();
        live_windows_.push_back(raw);
        window->set_destroy_notify([this, raw] { on_window_destroyed(raw); });
        return window;
    }
    Result<std::unique_ptr<WebView>> create_webview(Window& window) override {
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        if (win32_window == nullptr || win32_window->hwnd() == nullptr) {
            return std::unexpected(Status::InvalidArgument);
        }
        return std::make_unique<Win32WebView>(win32_window->hwnd(), win32_window->transparent());
    }
    void configure_webview_user_data(std::string_view app_id,
                                     std::string_view override_dir) override {
        win32_detail::environment_host().configure_user_data_dir(std::string(app_id),
                                                                 std::string(override_dir));
    }
    int run() override {
        // 进入消息循环的线程即 UI 线程（post 任务在下方 drain）。
        ui_thread_ = std::this_thread::get_id();
        if (quit_requested_) {
            return 0;  // #22：run 未起时 quit() 置旗，入口直返（x11 同形态）。
        }
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == win32_detail::kTaskMessage) {
                tasks_.drain();
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return static_cast<int>(msg.wParam);
    }
    // run() 未启动的装配期按 UI 线程处理（保持单线程直调语义，见平台接口注释）。
    bool running_on_ui_thread() const override {
        return !ui_thread_.has_value() || std::this_thread::get_id() == *ui_thread_;
    }
    // #22：PostQuitMessage 只投调用线程队列——非 UI 线程直调时 WM_QUIT 永不达
    // UI 循环＝挂死。run 已起＝经 tasks_ 通道转发到绑定线程执行；未起＝置旗，
    // run() 入口直返。fire-and-forget，不接 promise（兑现后 future 反成死锁面）。
    void quit() override {
        if (ui_thread_.has_value()) {
            post([] { PostQuitMessage(0); });
            return;
        }
        quit_requested_ = true;
        if (ui_thread_.has_value()) {  // 置旗窗口期 run() 刚起：补转发
            post([] { PostQuitMessage(0); });
        }
    }
    void post(std::function<void()> task) override { tasks_.post(std::move(task)); }
    // #21：与 cocoa 对齐——关闭副窗只摘登记，主循环只在最后一个存活框架
    // 顶层窗销毁时退出；开关置 false（托盘常驻类）则窗销毁永不触发退出。
    void set_exit_on_last_window_closed(bool exit) override { exit_on_last_window_closed_ = exit; }
    bool simulate_webview_crash(WebView& view) override {
        auto* win32_view = dynamic_cast<Win32WebView*>(&view);
        if (win32_view == nullptr) {
            return false;
        }
        const CrashCallback callback = win32_view->crash_callback();
        if (!callback) {
            return false;
        }
        callback();
        return true;
    }
    bool simulate_file_drop(WebView& view, std::vector<std::string> paths) override {
        auto* win32_view = dynamic_cast<Win32WebView*>(&view);
        return win32_view != nullptr && win32_view->simulate_file_drop(paths);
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
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        if (win32_window == nullptr) {
            return false;
        }
        if (!system_.set_menu_bar(win32_window->hwnd(), menu, std::move(command))) {
            return false;
        }
        win32_window->set_menu_command_handler(
            [this](UINT command_id) { (void)system_.dispatch_menu_command(command_id); });
        return true;
    }

    void set_session_end_handler(SessionEndHandler handler) override {
        session_end_handler_ = std::move(handler);
    }
    bool session_end_query_supported() const override { return true; }

    bool confirm_dialog(Window& window, const ConfirmDialogOptions& options) override {
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        const HWND parent = win32_window != nullptr ? win32_window->hwnd() : nullptr;
        const std::wstring title = win32_detail::utf8_to_utf16(options.title);
        const std::wstring message = win32_detail::utf8_to_utf16(options.message);
        const std::wstring confirm = win32_detail::utf8_to_utf16(
            options.confirm_label.empty() ? std::string("确定") : options.confirm_label);
        const std::wstring cancel = win32_detail::utf8_to_utf16(
            options.cancel_label.empty() ? std::string("取消") : options.cancel_label);

        // TaskDialogIndirect 只在 comctl32 v6 提供，而进程可能未启用 v6
        // activation context。不能静态按序号链接，否则程序在进入 main 前就因
        // STATUS_ENTRYPOINT_NOT_FOUND 无法启动。这里运行时探测，失败回退到
        // 始终可用的 MessageBox（按钮为系统本地化的确定/取消）。
        using TaskDialogIndirectFn = HRESULT(WINAPI*)(const TASKDIALOGCONFIG*, int*, int*, BOOL*);
        const HMODULE comctl32 = LoadLibraryW(L"comctl32.dll");
        const auto task_dialog_indirect = comctl32 != nullptr
                                              ? reinterpret_cast<TaskDialogIndirectFn>(
                                                    GetProcAddress(comctl32, "TaskDialogIndirect"))
                                              : nullptr;
        if (task_dialog_indirect != nullptr) {
            TASKDIALOG_BUTTON buttons[] = {
                {IDOK, confirm.c_str()},
                {IDCANCEL, cancel.c_str()},
            };
            TASKDIALOGCONFIG config{};
            config.cbSize = sizeof(config);
            config.hwndParent = parent;
            config.hInstance = GetModuleHandleW(nullptr);
            config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
            config.pszWindowTitle = title.c_str();
            config.pszMainIcon = TD_WARNING_ICON;
            config.pszContent = message.c_str();
            config.pButtons = buttons;
            config.cButtons = ARRAYSIZE(buttons);
            config.nDefaultButton = IDCANCEL;
            int pressed = IDCANCEL;
            const HRESULT hr = task_dialog_indirect(&config, &pressed, nullptr, nullptr);
            if (SUCCEEDED(hr)) {
                return pressed == IDOK;
            }
        }
        const int result = MessageBoxW(parent, message.c_str(), title.c_str(),
                                       MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2);
        return result == IDOK;
    }

    // 三选一：保存 / 不保存 / 取消。优先 TaskDialogIndirect 保留自定义文案；
    // 回退 MessageBox 时用系统本地化的「是 / 否 / 取消」，语义仍是保存确认。
    ConfirmDialogChoice confirm_save_dialog(Window& window,
                                            const ConfirmDialogOptions& options) override {
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        const HWND parent = win32_window != nullptr ? win32_window->hwnd() : nullptr;
        const std::wstring title = win32_detail::utf8_to_utf16(options.title);
        const std::wstring message = win32_detail::utf8_to_utf16(options.message);
        const std::wstring save = win32_detail::utf8_to_utf16(
            options.save_label.empty() ? std::string("保存") : options.save_label);
        const std::wstring discard = win32_detail::utf8_to_utf16(
            options.confirm_label.empty() ? std::string("不保存") : options.confirm_label);
        const std::wstring cancel = win32_detail::utf8_to_utf16(
            options.cancel_label.empty() ? std::string("取消") : options.cancel_label);

        using TaskDialogIndirectFn = HRESULT(WINAPI*)(const TASKDIALOGCONFIG*, int*, int*, BOOL*);
        const HMODULE comctl32 = LoadLibraryW(L"comctl32.dll");
        const auto task_dialog_indirect = comctl32 != nullptr
                                              ? reinterpret_cast<TaskDialogIndirectFn>(
                                                    GetProcAddress(comctl32, "TaskDialogIndirect"))
                                              : nullptr;
        if (task_dialog_indirect != nullptr) {
            TASKDIALOG_BUTTON buttons[] = {
                {IDYES, save.c_str()},
                {IDNO, discard.c_str()},
                {IDCANCEL, cancel.c_str()},
            };
            TASKDIALOGCONFIG config{};
            config.cbSize = sizeof(config);
            config.hwndParent = parent;
            config.hInstance = GetModuleHandleW(nullptr);
            config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
            config.pszWindowTitle = title.c_str();
            config.pszMainIcon = TD_WARNING_ICON;
            config.pszContent = message.c_str();
            config.pButtons = buttons;
            config.cButtons = ARRAYSIZE(buttons);
            config.nDefaultButton = IDYES;
            int pressed = IDCANCEL;
            const HRESULT hr = task_dialog_indirect(&config, &pressed, nullptr, nullptr);
            if (SUCCEEDED(hr)) {
                if (pressed == IDYES) {
                    return ConfirmDialogChoice::Save;
                }
                if (pressed == IDNO) {
                    return ConfirmDialogChoice::Discard;
                }
                return ConfirmDialogChoice::Cancel;
            }
        }
        const int result = MessageBoxW(parent, message.c_str(), title.c_str(),
                                       MB_YESNOCANCEL | MB_ICONWARNING | MB_DEFBUTTON1);
        if (result == IDYES) {
            return ConfirmDialogChoice::Save;
        }
        if (result == IDNO) {
            return ConfirmDialogChoice::Discard;
        }
        return ConfirmDialogChoice::Cancel;
    }

    bool dialog_supported() const override { return true; }
    bool show_file_dialog(Window& window, const FileDialogOptions& options,
                          FileDialogCallback callback) override {
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        if (win32_window == nullptr) {
            return false;
        }
        return system_.show_file_dialog(win32_window->hwnd(), options, std::move(callback));
    }

    // ---------- 全局快捷键（#8 WP1，win32_hotkey.h）----------
    bool hotkey_supported() const override { return hotkeys_.supported(); }
    Status register_hotkey(std::string_view id, std::string_view combo,
                           std::function<void()> on_hit) override {
        return hotkeys_.register_hotkey(id, combo, std::move(on_hit));
    }
    bool unregister_hotkey(std::string_view id) override { return hotkeys_.unregister_hotkey(id); }

    // ---------- 开机自启（#8 WP2，win32_autostart.h）----------
    void configure_autostart(std::string_view app_id) override { autostart_.set_app_id(app_id); }
    bool autostart_supported() const override { return autostart_.supported(); }
    Status set_autostart(bool enable, std::string_view extra_args) override {
        return autostart_.set(enable, extra_args);
    }
    std::optional<bool> autostart_enabled() const override { return autostart_.enabled(); }

   private:
    // WM_DESTROY 回拨（UI 线程）：先摘登记再做末窗判定，与销毁栈解耦。
    void on_window_destroyed(win32_detail::Win32Window* window) {
        live_windows_.erase(std::remove(live_windows_.begin(), live_windows_.end(), window),
                            live_windows_.end());
        if (exit_on_last_window_closed_ && live_windows_.empty()) {
            PostQuitMessage(0);
        }
    }

    bool handle_session_end(const SessionEndInfo& info) {
        if (!session_end_handler_) {
            return true;
        }
        if (info.phase == SessionEndPhase::End) {
            if (!end_notified_) {
                end_notified_ = true;
                (void)session_end_handler_(info);
            }
            return true;
        }

        // 每条 WM_QUERYENDSESSION 都重新询问。不能把“取消”跨消息缓存到
        // WM_ENDSESSION(FALSE)：合成广播、资源管理器重试或取消后的下一次
        // 关机都可能没有清晰的轮次边界，缓存会吞掉后续真实询问。
        // 多顶层窗口可能各自触发一次确认，这是当前已知边界。
        end_notified_ = false;
        const bool allowed = session_end_handler_(info);
        return allowed || info.critical;
    }

    HRESULT com_hr_ = E_FAIL;
    // run() 入口记录的消息循环线程；空表示尚未启动主循环。
    std::optional<std::thread::id> ui_thread_;
    // #22：run 未起时 quit() 的挂起退出旗（跨线程读写，置位后不清除）。
    std::atomic<bool> quit_requested_{false};
    win32_detail::TaskQueue tasks_;
    win32_detail::SystemIntegration system_;
    // 热键宿主（message-only sink）：随平台构造/析构；析构即全量
    // UnregisterHotKey。Runtime 侧另有析构前全量注销纪律。
    win32_detail::HotkeyHub hotkeys_;
    // 自启登记（HKCU Run）：只存应用标识，状态一律回读注册表（无缓存）。
    win32_detail::AutostartRegistry autostart_;
    SessionEndHandler session_end_handler_;
    bool end_notified_ = false;
    // #21：存活框架顶层窗集合（仅 UI 线程读写）与末窗退出开关。
    std::vector<win32_detail::Win32Window*> live_windows_;
    bool exit_on_last_window_closed_ = true;
};

}  // namespace

std::unique_ptr<Platform> make_win32_platform() { return std::make_unique<Win32Platform>(); }

}  // namespace fns::kernel
