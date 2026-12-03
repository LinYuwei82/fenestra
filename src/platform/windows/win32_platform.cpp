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
#include <objbase.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/platform.h"
#include "webview2_environment.h"
#include "win32_accessibility.h"
#include "win32_dpi.h"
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
        return window;
    }
    Result<std::unique_ptr<WebView>> create_webview(Window& window) override {
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        if (win32_window == nullptr || win32_window->hwnd() == nullptr) {
            return std::unexpected(Status::InvalidArgument);
        }
        return std::make_unique<Win32WebView>(win32_window->hwnd());
    }
    void configure_webview_user_data(std::string_view app_id,
                                     std::string_view override_dir) override {
        win32_detail::environment_host().configure_user_data_dir(std::string(app_id),
                                                                 std::string(override_dir));
    }
    int run() override {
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
    void quit() override { PostQuitMessage(0); }
    void post(std::function<void()> task) override { tasks_.post(std::move(task)); }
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

    bool dialog_supported() const override { return true; }
    bool show_file_dialog(Window& window, const FileDialogOptions& options,
                          FileDialogCallback callback) override {
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        if (win32_window == nullptr) {
            return false;
        }
        return system_.show_file_dialog(win32_window->hwnd(), options, std::move(callback));
    }

   private:
    HRESULT com_hr_ = E_FAIL;
    win32_detail::TaskQueue tasks_;
    win32_detail::SystemIntegration system_;
};

}  // namespace

std::unique_ptr<Platform> make_win32_platform() { return std::make_unique<Win32Platform>(); }

}  // namespace fns::kernel
