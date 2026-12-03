// X11 后端（GTK3 + WebKitGTK）：窗口与平台组合点。
#include "webkit_compat.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/platform.h"
#include "x11_accessibility_gtk.h"
#include "x11_session.h"
#include "x11_system_gtk.h"
#include "x11_webview.h"

namespace fns::kernel {
namespace {

class X11Window final : public Window {
   public:
    explicit X11Window(GtkWidget* window) : window_(window) {
        // 垂直盒容器：菜单栏与 WebView 依次排布。
        box_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add(GTK_CONTAINER(window_), box_);
        // 关闭拦截（狗粮 #19 第三平台）：WM 删除协议（标题栏 X / Alt+F4）以
        // "delete-event" 到达。类内 lambda 可访问私有成员；返回 TRUE 悬置
        // GTK 默认销毁，FALSE 放行。
        g_signal_connect(window_, "delete-event",
                         G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer self) -> gboolean {
                             return static_cast<X11Window*>(self)->handle_delete_event() ? TRUE
                                                                                         : FALSE;
                         }),
                         this);
        g_signal_connect(window_, "focus-in-event",
                         G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer self) -> gboolean {
                             auto* window = static_cast<X11Window*>(self);
                             if (window->focus_handler_) {
                                 window->focus_handler_();
                             }
                             return FALSE;
                         }),
                         this);
    }

    ~X11Window() override {
        if (window_ != nullptr) {
            gtk_widget_destroy(window_);
            window_ = nullptr;
        }
    }

    void show() override {
        gtk_widget_show_all(window_);
        open_ = true;
    }

    void hide() override { gtk_widget_hide(window_); }

    // 程序化关闭：gtk_widget_destroy 直接销毁，不经 delete-event，天然绕过
    // 拦截——与 cocoa/win32 的 close() 即放行语义一致。
    void close() override {
        gtk_widget_destroy(window_);
        window_ = nullptr;
        open_ = false;
    }

    bool is_open() const override { return open_; }

    // 关闭拦截：非空 handler 后 WM 删除请求被悬置并回调一次；空 handler
    // 解除拦截，关闭行为回归默认。
    void set_close_request_handler(std::function<void()> handler) override {
        close_handler_ = std::move(handler);
    }

    void set_focus_handler(std::function<void()> handler) override {
        focus_handler_ = std::move(handler);
    }

    void set_title(std::string_view title) override {
        const std::string text(title);
        gtk_window_set_title(GTK_WINDOW(window_), text.c_str());
    }

    // GTK 通过 ATK 暴露组件名称；窗口标题与无障碍名称可独立设置。
    Status set_accessible_name(std::string_view name) override {
        return gtk_detail::apply_accessible_name(window_, name);
    }

    Status set_accessible_role(AccessibleRole role) override {
        return gtk_detail::apply_accessible_role(window_, role);
    }

    Extent client_size() const override {
        if (box_ == nullptr) {
            return {};
        }
        GtkAllocation allocation{};
        gtk_widget_get_allocation(box_, &allocation);
        return Extent{allocation.width, allocation.height};
    }

    void focus() override {
        gtk_window_present(GTK_WINDOW(window_));
        open_ = true;
    }

    bool set_parent(Window* parent) override {
        if (parent == nullptr) {
            gtk_window_set_transient_for(GTK_WINDOW(window_), nullptr);
            return true;
        }
        auto* other = dynamic_cast<X11Window*>(parent);
        if (other == nullptr) {
            return false;
        }
        gtk_window_set_transient_for(GTK_WINDOW(window_), GTK_WINDOW(other->handle()));
        return true;
    }

    bool set_modal(bool modal) override {
        if (gtk_window_get_transient_for(GTK_WINDOW(window_)) == nullptr) {
            return false;
        }
        gtk_window_set_modal(GTK_WINDOW(window_), modal ? TRUE : FALSE);
        return true;
    }

    GtkWidget* handle() const { return window_; }

    // WebView 与菜单栏的挂载容器。
    GtkWidget* content() const { return box_; }

   private:
    GtkWidget* window_;
    GtkWidget* box_ = nullptr;
    bool open_ = false;
    // 非空表示拦截 armed；delete-event 回调在 GTK 主循环（UI 线程）触发。
    std::function<void()> close_handler_;
    std::function<void()> focus_handler_;

    // 返回 true 悬置关闭，false 放行 GTK 默认销毁。
    bool handle_delete_event() {
        if (close_handler_) {
            close_handler_();
            return true;
        }
        return false;
    }
};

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
        g_signal_connect(window, "destroy", G_CALLBACK(on_window_destroy), this);
        windows_.push_back(GTK_WINDOW(window));
        session_.add_window(GTK_WINDOW(window));
        return std::make_unique<X11Window>(window);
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
        gtk_main();
        return 0;
    }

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

   private:
    static void on_window_destroy(GtkWidget* widget, gpointer user_data) {
        auto* self = static_cast<X11Platform*>(user_data);
        if (self != nullptr) {
            self->quit_requested_ = true;
            auto* gtk_window = GTK_WINDOW(widget);
            self->windows_.erase(
                std::remove(self->windows_.begin(), self->windows_.end(), gtk_window),
                self->windows_.end());
        }
        if (gtk_main_level() > 0) {
            gtk_main_quit();
        }
    }

    bool initialized_ = false;
    bool quit_requested_ = false;
    std::vector<GtkWindow*> windows_;
    gtk_detail::SessionIntegration session_;
    gtk_detail::SystemIntegration system_;
};

}  // namespace

std::unique_ptr<Platform> make_x11_platform() { return std::make_unique<X11Platform>(); }

}  // namespace fns::kernel
