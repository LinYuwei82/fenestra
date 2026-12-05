#pragma once

// Cocoa / WKWebView 后端的 WebView 声明；拖放、PDF、求值与标准编辑按能力
// 分布在不同翻译单元中实现。
#include <Cocoa/Cocoa.h>
#include <WebKit/WebKit.h>

#include <string>
#include <string_view>

#include "../webview_accessibility.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/platform.h"

@class FnsAssetHandler;
@class FnsMessageHandler;
@class FnsNavigationDelegate;

// WKWebView 子类：接管拖放结束事件，读取被拖文件真实路径后再交回 WebKit，
// 从而不破坏页面自身的 HTML5 拖放行为。
@interface FnsDragWebView : WKWebView
@property(nonatomic, copy) void (^on_files_dropped)(NSArray<NSString*>*);
@end

namespace fns::kernel::detail {

class CocoaWebView final : public WebViewAccessibilityBase {
   public:
    explicit CocoaWebView(NSWindow* window);
    ~CocoaWebView() override;

    bool load_url(std::string_view url) override;

    bool load_html(std::string_view html) override;

    void eval(std::string_view script) override;

    bool eval_with_result(std::string_view script, EvalCallback callback) override;

    bool export_pdf(std::string_view path, PdfExportCallback callback) override;

    // 原生打印面板：WKWebView 不实现 window.print()，必须走 NSPrintOperation。
    bool print() override;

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
    // WKWebView 是 NSView，可直接设置 native accessible label。
    Status set_accessible_name(std::string_view name) override;

    Status focus_webview_impl() override;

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

}  // namespace fns::kernel::detail
