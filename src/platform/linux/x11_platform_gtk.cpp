// X11 后端（GTK3 + WebKitGTK）：窗口与平台组合点。
#include "webkit_compat.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fns/kernel/platform.h"
#include "x11_accessibility_gtk.h"
#include "x11_autostart_gtk.h"
#include "x11_hotkey_gtk.h"
#include "x11_session.h"
#include "x11_system_gtk.h"
#include "x11_webview.h"
#include "x11_window.h"

namespace fns::kernel {
namespace {

class X11Platform final : public gtk_detail::AccessibilityPlatformBase {
   public:
    X11Platform() : initialized_(gtk_init_check(nullptr, nullptr) != FALSE) {
        session_.set_quit_callback([this] { quit(); });
        session_.set_registered_callback([this] {
            for (GtkWindow* window : windows_) {
                session_.add_window(window);
            }
        });
    }

    PlatformInfo info() const override { return {"x11", "webkitgtk", true}; }

    Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) override {
        if (!initialized_) {
            return std::unexpected(Status::Failed);
        }
        GtkWidget* window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        if (window == nullptr) {
            return std::unexpected(Status::Failed);
        }
        gtk_window_set_title(GTK_WINDOW(window), std::string(options.title).c_str());
        gtk_window_set_default_size(GTK_WINDOW(window), options.width, options.height);
        gtk_window_set_resizable(GTK_WINDOW(window), options.resizable ? TRUE : FALSE);
        // WP4 无边框：去 WM 装饰，拖拽/缩放归 hit-test 事件流（X11Window 内）。
        if (options.frameless) {
            gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
        }
        // WP4 透明：合成器在位才有 RGBA visual，取到即设（realize 前）；无
        // 合成器＝保持不透明回落（可观察、不崩，§3.4 分档契约）。
        if (options.transparent) {
            GdkScreen* screen = gtk_widget_get_screen(window);
            GdkVisual* rgba = gdk_screen_get_rgba_visual(screen);
            if (rgba != nullptr) {
                gtk_widget_set_visual(window, rgba);
            }
        }
        g_signal_connect(window, "destroy", G_CALLBACK(on_window_destroy), this);
        windows_.push_back(GTK_WINDOW(window));
        session_.add_window(GTK_WINDOW(window));
        return std::make_unique<X11Window>(window, options.frameless);
    }

    Result<std::unique_ptr<WebView>> create_webview(Window& window) override {
        auto* gtk_window = dynamic_cast<X11Window*>(&window);
        if (gtk_window == nullptr) {
            return std::unexpected(Status::InvalidArgument);
        }
        return std::make_unique<detail::GtkWebView>(gtk_window->content());
    }

    int run() override {
        if (quit_requested_) {
            return 0;
        }
        // 进入主循环的线程即 UI 线程（post 任务经 g_idle_add 在此线程执行）。
        ui_thread_ = std::this_thread::get_id();
        gtk_main();
        return 0;
    }

    // run() 未启动的装配期按 UI 线程处理（保持单线程直调语义，见平台接口注释）。
    bool running_on_ui_thread() const override {
        return !ui_thread_.has_value() || std::this_thread::get_id() == *ui_thread_;
    }

    // #21：末窗退出开关，on_window_destroy 消费（默认 YES，见平台接口注释）。
    void set_exit_on_last_window_closed(bool exit) override { exit_on_last_window_closed_ = exit; }

    void quit() override {
        quit_requested_ = true;
        // 循环已运行时通过空闲回调退出；尚未进入循环则由 run() 直接返回。
        if (gtk_main_level() > 0) {
            g_idle_add(
                +[](gpointer) -> gboolean {
                    if (gtk_main_level() > 0) {
                        gtk_main_quit();
                    }
                    return G_SOURCE_REMOVE;
                },
                nullptr);
        }
    }

    void set_session_end_handler(SessionEndHandler handler) override {
        session_.set_handler(std::move(handler));
    }

    // GTK 主循环空闲时执行；用堆上的 std::function 跨越 C 回调边界。
    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        auto* holder = new std::function<void()>(std::move(task));
        g_idle_add(
            +[](gpointer data) -> gboolean {
                auto* fn = static_cast<std::function<void()>*>(data);
                (*fn)();
                delete fn;
                return G_SOURCE_REMOVE;
            },
            holder);
    }

    bool simulate_webview_crash(WebView& view) override {
        auto* gtk_view = dynamic_cast<detail::GtkWebView*>(&view);
        if (gtk_view == nullptr) {
            return false;
        }
        const CrashCallback callback = gtk_view->crash_callback();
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
        auto* gtk_window = dynamic_cast<X11Window*>(&window);
        if (gtk_window == nullptr) {
            return false;
        }
        return system_.set_menu_bar(gtk_window->handle(), menu, std::move(command));
    }

    bool confirm_dialog(Window& window, const ConfirmDialogOptions& options) override {
        auto* gtk_window = dynamic_cast<X11Window*>(&window);
        GtkWindow* parent = gtk_window != nullptr ? GTK_WINDOW(gtk_window->handle()) : nullptr;
        GtkWidget* dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                                                   GTK_BUTTONS_NONE, "%s", options.title.c_str());
        if (dialog == nullptr) {
            return false;
        }
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s",
                                                 options.message.c_str());
        const std::string confirm = options.confirm_label.empty() ? "确定" : options.confirm_label;
        const std::string cancel = options.cancel_label.empty() ? "取消" : options.cancel_label;
        gtk_dialog_add_button(GTK_DIALOG(dialog), cancel.c_str(), GTK_RESPONSE_CANCEL);
        gtk_dialog_add_button(GTK_DIALOG(dialog), confirm.c_str(), GTK_RESPONSE_OK);
        gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
        const gint response = gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        return response == GTK_RESPONSE_OK;
    }

    // 三选一：保存 / 不保存 / 取消。GTK 的按钮从右往左按添加顺序堆叠，
    // 因此先加取消、再加不保存、最后加保存，使保存成为最右侧默认按钮。
    ConfirmDialogChoice confirm_save_dialog(Window& window,
                                            const ConfirmDialogOptions& options) override {
        auto* gtk_window = dynamic_cast<X11Window*>(&window);
        GtkWindow* parent = gtk_window != nullptr ? GTK_WINDOW(gtk_window->handle()) : nullptr;
        GtkWidget* dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                                                   GTK_BUTTONS_NONE, "%s", options.title.c_str());
        if (dialog == nullptr) {
            return ConfirmDialogChoice::Cancel;
        }
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s",
                                                 options.message.c_str());
        const std::string save = options.save_label.empty() ? "保存" : options.save_label;
        const std::string discard =
            options.confirm_label.empty() ? "不保存" : options.confirm_label;
        const std::string cancel = options.cancel_label.empty() ? "取消" : options.cancel_label;
        gtk_dialog_add_button(GTK_DIALOG(dialog), cancel.c_str(), GTK_RESPONSE_CANCEL);
        gtk_dialog_add_button(GTK_DIALOG(dialog), discard.c_str(), GTK_RESPONSE_NO);
        gtk_dialog_add_button(GTK_DIALOG(dialog), save.c_str(), GTK_RESPONSE_YES);
        gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_YES);
        const gint response = gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        if (response == GTK_RESPONSE_YES) {
            return ConfirmDialogChoice::Save;
        }
        if (response == GTK_RESPONSE_NO) {
            return ConfirmDialogChoice::Discard;
        }
        return ConfirmDialogChoice::Cancel;
    }

    bool dialog_supported() const override { return true; }
    bool show_file_dialog(Window& window, const FileDialogOptions& options,
                          FileDialogCallback callback) override {
        auto* gtk_window = dynamic_cast<X11Window*>(&window);
        if (gtk_window == nullptr) {
            return false;
        }
        return system_.show_file_dialog(gtk_window->handle(), options, std::move(callback));
    }

    // ---------- 全局快捷键（#8 WP1，实现见 x11_hotkey_gtk.cpp）----------
    bool hotkey_supported() const override { return hotkeys_.supported(); }
    Status register_hotkey(std::string_view id, std::string_view combo,
                           std::function<void()> on_hit) override {
        return hotkeys_.register_hotkey(id, combo, std::move(on_hit));
    }
    bool unregister_hotkey(std::string_view id) override { return hotkeys_.unregister_hotkey(id); }

    // ---------- 开机自启（#8 WP2，实现见 x11_autostart_gtk.cpp）----------
    void configure_autostart(std::string_view app_id) override { autostart_.set_app_id(app_id); }
    bool autostart_supported() const override { return autostart_.supported(); }
    Status set_autostart(bool enable, std::string_view extra_args) override {
        return autostart_.set(enable, extra_args);
    }
    std::optional<bool> autostart_enabled() const override { return autostart_.enabled(); }

   private:
    static void on_window_destroy(GtkWidget* widget, gpointer user_data) {
        auto* self = static_cast<X11Platform*>(user_data);
        if (self != nullptr) {
            auto* gtk_window = GTK_WINDOW(widget);
            self->windows_.erase(
                std::remove(self->windows_.begin(), self->windows_.end(), gtk_window),
                self->windows_.end());
            // #21：与 cocoa/win32 对齐——摘除后无存活窗且开关开启才请求退出；
            // 无条件 gtk_main_quit 会让关闭任意副窗杀掉主循环。
            if (self->exit_on_last_window_closed_ && self->windows_.empty()) {
                self->quit_requested_ = true;
                if (gtk_main_level() > 0) {
                    gtk_main_quit();
                }
            }
        }
    }

    bool initialized_ = false;
    bool quit_requested_ = false;
    bool exit_on_last_window_closed_ = true;
    // run() 入口记录的主循环线程；空表示尚未进入 gtk_main。
    std::optional<std::thread::id> ui_thread_;
    std::vector<GtkWindow*> windows_;
    gtk_detail::SessionIntegration session_;
    gtk_detail::SystemIntegration system_;
    // 热键抓取器：随平台构造/析构；构造时非 X11 display（Wayland）自然不支持。
    gtk_detail::X11HotkeyManager hotkeys_;
    // 自启登记（XDG autostart 桌面项）：只存应用标识，状态一律回读文件。
    gtk_detail::XdgAutostart autostart_;
};

}  // namespace

std::unique_ptr<Platform> make_x11_platform() { return std::make_unique<X11Platform>(); }

}  // namespace fns::kernel
