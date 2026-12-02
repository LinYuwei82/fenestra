#pragma once

// X11 / WebKitGTK 后端的 WebView 声明；拖放、PDF、求值与标准编辑按能力
// 分布在不同翻译单元中实现。
#include "webkit_compat.h"

#include <string_view>

#include "../webview_accessibility.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/platform.h"

namespace fns::kernel::detail {

class GtkWebView final : public WebViewAccessibilityBase {
   public:
    explicit GtkWebView(GtkWidget* container);
    ~GtkWebView() override;

    bool load_url(std::string_view url) override;

    bool load_html(std::string_view html) override;

    void eval(std::string_view script) override;

    bool eval_with_result(std::string_view script, EvalCallback callback) override;

    bool export_pdf(std::string_view path, PdfExportCallback callback) override;

    Status set_file_drop_handler(FileDropCallback callback) override;

    Status perform_standard_edit(StandardEditCommand command) override;

    void resize(int width, int height) override;

    void on_navigation_completed(NavigationCallback callback) override;

    void on_message(MessageCallback callback) override;

    void on_crashed(CrashCallback callback) override;

    void on_diagnostic(DiagnosticSink callback) override;

    // 供平台层模拟渲染进程崩溃（诊断/测试），回调在 WebView 之外调用。
    CrashCallback crash_callback() const { return crash_cb_; }

    void post_text(std::string_view text) override;

    void set_asset_provider(const AssetProvider* provider) override;

   protected:
    Status focus_webview_impl() override;

   private:
    static EvalResult make_eval_result(JSCValue* value, GError* error);

#ifdef FNS_HAVE_WEBKIT_ASYNC_JS
    static void on_eval_async(GObject* object, GAsyncResult* result, gpointer user_data);
#endif

    static void on_eval_sync(GObject* object, GAsyncResult* result, gpointer user_data);

    static void on_pdf_finished(WebKitPrintOperation* operation, gpointer user_data);

    static void on_pdf_failed(WebKitPrintOperation* operation, GError* error, gpointer user_data);

    // 读取被拖文件的真实路径；不改动 WebKit 的默认拖放处理。
    static void on_drag_data_received(GtkWidget* widget, GdkDragContext* context, gint x, gint y,
                                      GtkSelectionData* data, guint info, guint time,
                                      gpointer user_data);

    static void on_script_message(WebKitUserContentManager* manager, WebKitJavascriptResult* result,
                                  gpointer user_data);

    static void on_load_changed(WebKitWebView* webview, WebKitLoadEvent event, gpointer user_data);

    static gboolean on_load_failed(WebKitWebView* webview, WebKitLoadEvent event,
                                   gchar* failing_uri, GError* error, gpointer user_data);

    // 外链交给系统浏览器，避免顶掉应用界面；app:// 与回环开发地址仍留在应用内。
    static gboolean on_decide_policy(WebKitWebView* webview, WebKitPolicyDecision* decision,
                                     WebKitPolicyDecisionType type, gpointer user_data);

#ifdef FNS_HAVE_WEBKIT_CONSOLE_MESSAGE
    // WebKitGTK 把 CSP 违规上报为安全类 console 消息；按消息文本过滤避免误报。
    static void on_console_message(WebKitWebView* webview, WebKitConsoleMessage* message,
                                   gpointer user_data);
#endif

#ifdef FNS_HAVE_WEBKIT_WEB_PROCESS_TERMINATED
    static void on_web_process_terminated(WebKitWebView* webview,
                                          WebKitWebProcessTerminationReason reason,
                                          gpointer user_data);
#endif

    static void on_uri_scheme(WebKitURISchemeRequest* request, gpointer user_data);

    GtkWidget* web_ = nullptr;
    const AssetProvider* assets_ = nullptr;
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
    CrashCallback crash_cb_;
    DiagnosticSink diagnostic_cb_;
    FileDropCallback drop_cb_;
};

}  // namespace fns::kernel::detail
