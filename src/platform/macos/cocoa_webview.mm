#include "cocoa_webview.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "../webview_csp.h"
#include "cocoa_delegates.h"
#include "cocoa_text.h"

namespace fns::kernel::detail {
namespace {

// cocoa_text.h 的文本辅助位于全局 cocoa_detail；显式 using 声明避免与
// fns::kernel::cocoa_detail 同名，也避免 ObjC 消息参数里出现前导 ::。
using ::cocoa_detail::js_string_literal;
using ::cocoa_detail::to_ns;
using ::cocoa_detail::to_utf8;

}  // namespace

CocoaWebView::CocoaWebView(NSWindow* window) {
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
        [[WKUserScript alloc] initWithSource:to_ns(kCspViolationScript)
                               injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                            forMainFrameOnly:YES];
    [config.userContentController addUserScript:csp_script];

    webview_ = [[FnsDragWebView alloc] initWithFrame:window.contentView.bounds
                                       configuration:config];
    // WP4 透明链：宿主窗口非 opaque（apply_transparent_window 生效）时 WKWebView
    // 自身层改透明，页面未绘区才透出桌面；macOS 无 backgroundColor 属性，走
    // layer 通道。默认不透明形态不动。
    if (window.opaque == NO && CGColorGetAlpha(window.backgroundColor.CGColor) == 0) {
        webview_.wantsLayer = YES;
        webview_.layer.opaque = NO;
        webview_.layer.backgroundColor = [NSColor clearColor].CGColor;
    }
    webview_.navigationDelegate = navigation_delegate_;
    [window.contentView addSubview:webview_];

    message_handler_.on_message = ^(NSString* text) {
      if (message_cb_) {
          message_cb_(to_utf8(text));
      }
    };
    diag_handler_.on_message = ^(NSString* text) {
      try_report_csp_violation(to_utf8(text), diagnostic_cb_);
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

CocoaWebView::~CocoaWebView() {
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

bool CocoaWebView::load_url(std::string_view url) {
    NSURL* target = [NSURL URLWithString:to_ns(url)];
    if (target == nil) {
        return false;
    }
    [webview_ loadRequest:[NSURLRequest requestWithURL:target]];
    return true;
}

bool CocoaWebView::load_html(std::string_view html) {
    [webview_ loadHTMLString:to_ns(html) baseURL:[NSURL URLWithString:@"app://localhost/"]];
    return true;
}

void CocoaWebView::eval(std::string_view script) {
    [webview_ evaluateJavaScript:to_ns(script) completionHandler:nil];
}

void CocoaWebView::resize(int width, int height) {
    webview_.frame = NSMakeRect(0, 0, width, height);
}

void CocoaWebView::on_navigation_completed(NavigationCallback callback) {
    nav_cb_ = std::move(callback);
}

void CocoaWebView::on_message(MessageCallback callback) { message_cb_ = std::move(callback); }

void CocoaWebView::on_crashed(CrashCallback callback) { crash_cb_ = std::move(callback); }

void CocoaWebView::on_diagnostic(DiagnosticSink callback) {
    diagnostic_cb_ = std::move(callback);
    // ObjC 委托持有 sink 拷贝：注册发生在首次导航前，回填时机足够早。
    asset_handler_->diag = diagnostic_cb_;
    navigation_delegate_->diag = diagnostic_cb_;
}

void CocoaWebView::post_text(std::string_view text) {
    NSString* literal = js_string_literal(to_ns(text));
    NSString* script =
        [NSString stringWithFormat:@"window.__fns&&window.__fns._receive(%@);", literal];
    [webview_ evaluateJavaScript:script completionHandler:nil];
}

void CocoaWebView::set_asset_provider(const AssetProvider* provider) {
    asset_handler_.provider = provider;
}

Status CocoaWebView::set_accessible_name(std::string_view name) {
    if (name.empty()) {
        return Status::InvalidArgument;
    }
    @autoreleasepool {
        [webview_ setAccessibilityLabel:to_ns(name)];
    }
    return Status::Ok;
}

Status CocoaWebView::focus_webview_impl() {
    if (webview_.window == nil) {
        return Status::Failed;
    }
    [webview_.window makeFirstResponder:webview_];
    return Status::Ok;
}

}  // namespace fns::kernel::detail
