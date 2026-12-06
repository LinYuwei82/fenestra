#include "x11_webview.h"

#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/diagnostic.h"
#include "fns/kernel/url_policy.h"
#include "x11_text.h"

namespace fns::kernel::detail {

GtkWebView::GtkWebView(GtkWidget* container) {
    WebKitUserContentManager* manager = webkit_user_content_manager_new();
    webkit_user_content_manager_register_script_message_handler(manager, "fns");
    g_signal_connect(manager, "script-message-received::fns", G_CALLBACK(on_script_message), this);

    web_ = webkit_web_view_new_with_user_content_manager(manager);
    g_signal_connect(web_, "load-changed", G_CALLBACK(on_load_changed), this);
    g_signal_connect(web_, "load-failed", G_CALLBACK(on_load_failed), this);
    g_signal_connect(web_, "decide-policy", G_CALLBACK(on_decide_policy), this);
    // 文件拖放：读取 text/uri-list 后仍放行 WebKit 的默认处理。
    g_signal_connect(web_, "drag-data-received", G_CALLBACK(on_drag_data_received), this);
#ifdef FNS_HAVE_WEBKIT_CONSOLE_MESSAGE
    // 渲染进程 console 的安全消息（CSP 违规等）转成结构化诊断日志。
    g_signal_connect(web_, "console-message", G_CALLBACK(on_console_message), this);
#endif
#ifdef FNS_HAVE_WEBKIT_WEB_PROCESS_TERMINATED
    g_signal_connect(web_, "web-process-terminated", G_CALLBACK(on_web_process_terminated), this);
#endif

    WebKitWebContext* context = webkit_web_view_get_context(WEBKIT_WEB_VIEW(web_));
    webkit_web_context_register_uri_scheme(context, "app", on_uri_scheme, this, nullptr);

    // 竖排 GtkBox 上 gtk_container_add 等价 pack_start(expand=FALSE)，webview
    // 会塌成 1 像素高（#27）；必须显式 expand＋fill 吃满剩余高度。
    gtk_box_pack_start(GTK_BOX(container), web_, TRUE, TRUE, 0);
}

GtkWebView::~GtkWebView() {
    if (web_ != nullptr) {
        gtk_widget_destroy(web_);
        web_ = nullptr;
    }
}

bool GtkWebView::load_url(std::string_view url) {
    const std::string text(url);
    webkit_web_view_load_uri(WEBKIT_WEB_VIEW(web_), text.c_str());
    return true;
}

bool GtkWebView::load_html(std::string_view html) {
    const std::string text(html);
    webkit_web_view_load_html(WEBKIT_WEB_VIEW(web_), text.c_str(), "app://localhost/");
    return true;
}

void GtkWebView::eval(std::string_view script) {
    const std::string text(script);
    webkit_web_view_evaluate_javascript(WEBKIT_WEB_VIEW(web_), text.c_str(),
                                        static_cast<gssize>(text.size()), nullptr, nullptr, nullptr,
                                        nullptr, nullptr);
}

void GtkWebView::resize(int width, int height) { gtk_widget_set_size_request(web_, width, height); }

void GtkWebView::on_navigation_completed(NavigationCallback callback) {
    nav_cb_ = std::move(callback);
}

void GtkWebView::on_message(MessageCallback callback) { message_cb_ = std::move(callback); }

void GtkWebView::on_crashed(CrashCallback callback) { crash_cb_ = std::move(callback); }

void GtkWebView::on_diagnostic(DiagnosticSink callback) { diagnostic_cb_ = std::move(callback); }

void GtkWebView::post_text(std::string_view text) {
    const std::string script =
        "window.__fns&&window.__fns._receive(" + gtk_detail::js_string_literal(text) + ");";
    eval(script);
}

void GtkWebView::set_asset_provider(const AssetProvider* provider) { assets_ = provider; }

Status GtkWebView::focus_webview_impl() {
    if (web_ == nullptr) {
        return Status::Failed;
    }
    gtk_widget_grab_focus(web_);
    return Status::Ok;
}

void GtkWebView::on_script_message(WebKitUserContentManager* manager,
                                   WebKitJavascriptResult* result, gpointer user_data) {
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

void GtkWebView::on_load_changed(WebKitWebView* webview, WebKitLoadEvent event,
                                 gpointer user_data) {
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

gboolean GtkWebView::on_load_failed(WebKitWebView* webview, WebKitLoadEvent event,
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

gboolean GtkWebView::on_decide_policy(WebKitWebView* webview, WebKitPolicyDecision* decision,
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

#ifdef FNS_HAVE_WEBKIT_CONSOLE_MESSAGE
void GtkWebView::on_console_message(WebKitWebView* webview, WebKitConsoleMessage* message,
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
    fns::kernel::Diagnostic::report(self->diagnostic_cb_, "csp.violated", uri, "renderer_console",
                                    fns::kernel::Diagnostic::csp_violation(uri, ""));
}
#endif

#ifdef FNS_HAVE_WEBKIT_WEB_PROCESS_TERMINATED
void GtkWebView::on_web_process_terminated(WebKitWebView* webview,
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

void GtkWebView::on_uri_scheme(WebKitURISchemeRequest* request, gpointer user_data) {
    auto* self = static_cast<GtkWebView*>(user_data);
    const gchar* uri = webkit_uri_scheme_request_get_uri(request);
    const auto path = fns::kernel::asset_path_from_url(uri != nullptr ? uri : "");
    if (!path.has_value() || self == nullptr || self->assets_ == nullptr) {
        GError* error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "asset not found");
        webkit_uri_scheme_request_finish_error(request, error);
        g_error_free(error);
        return;
    }
    bool used_404 = false;
    const auto content =
        fns::kernel::load_asset_or_404(*self->assets_, *path, used_404, self->diagnostic_cb_);
    if (!content.has_value()) {
        GError* error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "asset not found");
        webkit_uri_scheme_request_finish_error(request, error);
        g_error_free(error);
        return;
    }

    const std::string mime =
        used_404 ? std::string("text/html") : std::string(fns::kernel::mime_type_for(*path));
    GInputStream* stream = g_memory_input_stream_new_from_data(
        g_memdup2(content->data(), content->size()), static_cast<gssize>(content->size()), g_free);
    webkit_uri_scheme_request_finish(request, stream, static_cast<gint64>(content->size()),
                                     mime.c_str());
    g_object_unref(stream);
}

}  // namespace fns::kernel::detail
