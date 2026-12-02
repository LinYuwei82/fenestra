// X11 后端（GTK3 + WebKitGTK）：窗口、WebView、app:// 协议与 messageHandlers.fns。
#include <gtk/gtk.h>
#include <jsc/jsc.h>
#include <webkit2/webkit2.h>

#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "../webview_accessibility.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/diagnostic.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/url_policy.h"
#include "x11_accessibility_gtk.h"
#include "x11_system_gtk.h"
#include "x11_text.h"

namespace fns::kernel {
namespace {

class X11Window final : public Window {
   public:
    explicit X11Window(GtkWidget* window) : window_(window) {
        // 垂直盒容器：菜单栏与 WebView 依次排布。
        box_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add(GTK_CONTAINER(window_), box_);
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

    void close() override {
        gtk_widget_destroy(window_);
        window_ = nullptr;
        open_ = false;
    }

    bool is_open() const override { return open_; }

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
};

class GtkWebView final : public detail::WebViewAccessibilityBase {
   public:
    explicit GtkWebView(GtkWidget* container) {
        WebKitUserContentManager* manager = webkit_user_content_manager_new();
        webkit_user_content_manager_register_script_message_handler(manager, "fns");
        g_signal_connect(manager, "script-message-received::fns", G_CALLBACK(on_script_message),
                         this);

        web_ = webkit_web_view_new_with_user_content_manager(manager);
        g_signal_connect(web_, "load-changed", G_CALLBACK(on_load_changed), this);
        g_signal_connect(web_, "load-failed", G_CALLBACK(on_load_failed), this);
        g_signal_connect(web_, "decide-policy", G_CALLBACK(on_decide_policy), this);
#if !WEBKIT_CHECK_VERSION(2, 44, 0)
        // 渲染进程 console 的安全消息（CSP 违规等）转成结构化诊断日志。
        g_signal_connect(web_, "console-message", G_CALLBACK(on_console_message), this);
#endif
#if WEBKIT_CHECK_VERSION(2, 34, 0)
        g_signal_connect(web_, "web-process-terminated", G_CALLBACK(on_web_process_terminated),
                         this);
#endif

        WebKitWebContext* context = webkit_web_view_get_context(WEBKIT_WEB_VIEW(web_));
        webkit_web_context_register_uri_scheme(context, "app", on_uri_scheme, this, nullptr);

        gtk_container_add(GTK_CONTAINER(container), web_);
    }

    // 销毁 WebView 时必须移除 GTK 子控件，否则崩溃重启会在容器里叠加旧视图。
    ~GtkWebView() override {
        if (web_ != nullptr) {
            gtk_widget_destroy(web_);
            web_ = nullptr;
        }
    }

    bool load_url(std::string_view url) override {
        const std::string text(url);
        webkit_web_view_load_uri(WEBKIT_WEB_VIEW(web_), text.c_str());
        return true;
    }

    bool load_html(std::string_view html) override {
        const std::string text(html);
        webkit_web_view_load_html(WEBKIT_WEB_VIEW(web_), text.c_str(), "app://localhost/");
        return true;
    }

    void eval(std::string_view script) override {
        const std::string text(script);
        webkit_web_view_evaluate_javascript(WEBKIT_WEB_VIEW(web_), text.c_str(),
                                            static_cast<gssize>(text.size()), nullptr, nullptr,
                                            nullptr, nullptr, nullptr);
    }

    void resize(int width, int height) override {
        gtk_widget_set_size_request(web_, width, height);
    }

    void on_navigation_completed(NavigationCallback callback) override {
        nav_cb_ = std::move(callback);
    }

    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }

    void on_crashed(CrashCallback callback) override { crash_cb_ = std::move(callback); }

    void on_diagnostic(DiagnosticSink callback) override { diagnostic_cb_ = std::move(callback); }

    // 供平台层模拟渲染进程崩溃（诊断/测试），回调在 WebView 之外调用。
    CrashCallback crash_callback() const { return crash_cb_; }

    void post_text(std::string_view text) override {
        const std::string script =
            "window.__fns&&window.__fns._receive(" + gtk_detail::js_string_literal(text) + ");";
        eval(script);
    }

    void set_asset_provider(const AssetProvider* provider) override { assets_ = provider; }

   protected:
    Status focus_webview_impl() override {
        if (web_ == nullptr) {
            return Status::Failed;
        }
        gtk_widget_grab_focus(web_);
        return Status::Ok;
    }

   private:
    static void on_script_message(WebKitUserContentManager* manager, WebKitJavascriptResult* result,
                                  gpointer user_data) {
        (void)manager;
        auto* self = static_cast<GtkWebView*>(user_data);
        if (self == nullptr || result == nullptr || self->message_cb_ == nullptr) {
            return;
        }
        JSCValue* value = webkit_javascript_result_get_js_value(result);
        if (value == nullptr) {
            return;
        }
        gchar* text = jsc_value_to_string(value);
        if (text != nullptr) {
            self->message_cb_(std::string_view(text));
            g_free(text);
        }
    }

    static void on_load_changed(WebKitWebView* webview, WebKitLoadEvent event, gpointer user_data) {
        (void)webview;
        if (event != WEBKIT_LOAD_FINISHED) {
            return;
        }
        auto* self = static_cast<GtkWebView*>(user_data);
        if (self != nullptr) {
            self->reapply_accessibility();
            if (self->nav_cb_) {
                self->nav_cb_(true);
            }
        }
    }

    static gboolean on_load_failed(WebKitWebView* webview, WebKitLoadEvent event,
                                   gchar* failing_uri, GError* error, gpointer user_data) {
        (void)webview;
        (void)event;
        (void)failing_uri;
        (void)error;
        auto* self = static_cast<GtkWebView*>(user_data);
        if (self != nullptr && self->nav_cb_) {
            self->nav_cb_(false);
        }
        return FALSE;
    }

    // 外链交给系统浏览器，避免顶掉应用界面；app:// 与回环开发地址仍留在应用内。
    static gboolean on_decide_policy(WebKitWebView* webview, WebKitPolicyDecision* decision,
                                     WebKitPolicyDecisionType type, gpointer user_data) {
        (void)webview;
        auto* self = static_cast<GtkWebView*>(user_data);
        if (self == nullptr || type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION) {
            return FALSE;
        }
        auto* navigation = WEBKIT_NAVIGATION_POLICY_DECISION(decision);
        WebKitURIRequest* request = webkit_navigation_policy_decision_get_request(navigation);
        if (request == nullptr) {
            return FALSE;
        }
        const gchar* uri = webkit_uri_request_get_uri(request);
        if (uri == nullptr || !fns::kernel::should_open_in_system_browser(uri)) {
            return FALSE;
        }
        fns::kernel::Diagnostic::report(
            self->diagnostic_cb_, "navigation.intercepted", uri, "external_scheme",
            fns::kernel::Diagnostic::navigation_intercepted(uri, "external_scheme"));
        webkit_policy_decision_ignore(decision);
        g_app_info_launch_default_for_uri(uri, nullptr, nullptr);
        return TRUE;
    }

    // WebKitGTK 2.40 弃用、2.44 移除了 console-message 信号与
    // WebKitConsoleMessage（umbrella 不再包含该类型），故仅 <2.44 可挂钩；
    // 更新版本拿不到渲染进程安全消息，按约定留空不伪造。
#if !WEBKIT_CHECK_VERSION(2, 44, 0)
    // WebKitGTK 把 CSP 违规上报为安全类 console 消息；按消息文本过滤避免误报。
    static void on_console_message(WebKitWebView* webview, WebKitConsoleMessage* message,
                                   gpointer user_data) {
        (void)webview;
        auto* self = static_cast<GtkWebView*>(user_data);
        if (self == nullptr || message == nullptr) {
            return;
        }
        const gchar* text = webkit_console_message_get_text(message);
        if (text == nullptr || std::strstr(text, "Content Security Policy") == nullptr) {
            return;
        }
        const gchar* page_uri = webkit_web_view_get_uri(WEBKIT_WEB_VIEW(self->web_));
        const std::string uri = page_uri != nullptr ? std::string(page_uri) : std::string();
        fns::kernel::Diagnostic::report(self->diagnostic_cb_, "csp.violated", uri,
                                        "renderer_console",
                                        fns::kernel::Diagnostic::csp_violation(uri, ""));
    }
#endif

#if WEBKIT_CHECK_VERSION(2, 34, 0)
    static void on_web_process_terminated(WebKitWebView* webview,
                                          WebKitWebProcessTerminationReason reason,
                                          gpointer user_data) {
        (void)webview;
        (void)reason;
        auto* self = static_cast<GtkWebView*>(user_data);
        if (self != nullptr && self->crash_cb_) {
            self->crash_cb_();
        }
    }
#endif

    static void on_uri_scheme(WebKitURISchemeRequest* request, gpointer user_data) {
        auto* self = static_cast<GtkWebView*>(user_data);
        const gchar* uri = webkit_uri_scheme_request_get_uri(request);
        const auto path = fns::kernel::asset_path_from_url(uri != nullptr ? uri : "");
        if (!path.has_value() || self == nullptr || self->assets_ == nullptr) {
            GError* error =
                g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "asset not found");
            webkit_uri_scheme_request_finish_error(request, error);
            g_error_free(error);
            return;
        }
        bool used_404 = false;
        const auto content =
            fns::kernel::load_asset_or_404(*self->assets_, *path, used_404, self->diagnostic_cb_);
        if (!content.has_value()) {
            GError* error =
                g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "asset not found");
            webkit_uri_scheme_request_finish_error(request, error);
            g_error_free(error);
            return;
        }

        const std::string mime =
            used_404 ? std::string("text/html") : std::string(fns::kernel::mime_type_for(*path));
        GInputStream* stream =
            g_memory_input_stream_new_from_data(g_memdup2(content->data(), content->size()),
                                                static_cast<gssize>(content->size()), g_free);
        webkit_uri_scheme_request_finish(request, stream, static_cast<gint64>(content->size()),
                                         mime.c_str());
        g_object_unref(stream);
    }

    GtkWidget* web_ = nullptr;
    const AssetProvider* assets_ = nullptr;
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
    CrashCallback crash_cb_;
    DiagnosticSink diagnostic_cb_;
};

class X11Platform final : public gtk_detail::AccessibilityPlatformBase {
   public:
    X11Platform() : initialized_(gtk_init_check(nullptr, nullptr) != FALSE) {}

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
        return std::make_unique<X11Window>(window);
    }

    Result<std::unique_ptr<WebView>> create_webview(Window& window) override {
        auto* gtk_window = dynamic_cast<X11Window*>(&window);
        if (gtk_window == nullptr) {
            return std::unexpected(Status::InvalidArgument);
        }
        return std::make_unique<GtkWebView>(gtk_window->content());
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
        auto* gtk_view = dynamic_cast<GtkWebView*>(&view);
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
        (void)widget;
        auto* self = static_cast<X11Platform*>(user_data);
        if (self != nullptr) {
            self->quit_requested_ = true;
        }
        if (gtk_main_level() > 0) {
            gtk_main_quit();
        }
    }

    bool initialized_ = false;
    bool quit_requested_ = false;
    gtk_detail::SystemIntegration system_;
};

}  // namespace

std::unique_ptr<Platform> make_x11_platform() { return std::make_unique<X11Platform>(); }

}  // namespace fns::kernel
