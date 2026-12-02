#pragma once

// WKWebView 委托：app:// 资源应答、前端消息转交与导航政策（外链交给系统浏览器）。
#include <Cocoa/Cocoa.h>
#include <WebKit/WebKit.h>

#include <optional>
#include <string>

#include "cocoa_text.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/diagnostic.h"
#include "fns/kernel/url_policy.h"

// app:// 协议处理器：把请求路径交给 AssetProvider，未命中回退站点 404.html。
@interface FnsAssetHandler : NSObject <WKURLSchemeHandler> {
   @public
    // 诊断 sink：宿主 WebView 注册后回填，未注册时保持空（只落 JSONL）。
    fns::kernel::DiagnosticSink diag;
}
@property(nonatomic, assign) const fns::kernel::AssetProvider* provider;
@end

@implementation FnsAssetHandler

- (void)webView:(WKWebView*)webView startURLSchemeTask:(id<WKURLSchemeTask>)task {
    (void)webView;
    NSURL* url = task.request.URL;
    const auto path = fns::kernel::asset_path_from_url(cocoa_detail::to_utf8(url.absoluteString));
    bool used_404 = false;
    std::optional<std::string> content;
    if (path.has_value() && self.provider != nullptr) {
        content = fns::kernel::load_asset_or_404(*self.provider, *path, used_404, self->diag);
    }
    if (!content.has_value()) {
        NSData* body = [NSData dataWithBytes:"asset not found" length:15];
        NSHTTPURLResponse* response =
            [[NSHTTPURLResponse alloc] initWithURL:url
                                        statusCode:404
                                       HTTPVersion:@"HTTP/1.1"
                                      headerFields:@{@"Content-Type" : @"text/plain"}];
        [task didReceiveResponse:response];
        [task didReceiveData:body];
        [task didFinish];
        return;
    }

    NSData* body = [NSData dataWithBytes:content->data() length:content->size()];
    NSString* mime =
        used_404 ? @"text/html" : cocoa_detail::to_ns(fns::kernel::mime_type_for(*path));
    NSHTTPURLResponse* response = [[NSHTTPURLResponse alloc]
         initWithURL:url
          statusCode:used_404 ? 404 : 200
         HTTPVersion:@"HTTP/1.1"
        headerFields:@{@"Content-Type" : mime, @"Cache-Control" : @"no-cache"}];
    [task didReceiveResponse:response];
    [task didReceiveData:body];
    [task didFinish];
}

- (void)webView:(WKWebView*)webView stopURLSchemeTask:(id<WKURLSchemeTask>)task {
    (void)webView;
    (void)task;
}

@end

// 前端消息（window.webkit.messageHandlers.fns）转交内核回调。
@interface FnsMessageHandler : NSObject <WKScriptMessageHandler>
@property(nonatomic, copy) void (^on_message)(NSString*);
@end

@implementation FnsMessageHandler

- (void)userContentController:(WKUserContentController*)controller
      didReceiveScriptMessage:(WKScriptMessage*)message {
    (void)controller;
    if (self.on_message == nil || ![message.body isKindOfClass:[NSString class]]) {
        return;
    }
    self.on_message((NSString*)message.body);
}

@end

// 导航完成、渲染进程崩溃回调与导航政策。
@interface FnsNavigationDelegate : NSObject <WKNavigationDelegate> {
   @public
    // 诊断 sink：宿主 WebView 注册后回填，未注册时保持空（只落 JSONL）。
    fns::kernel::DiagnosticSink diag;
}
@property(nonatomic, copy) void (^on_finish)(BOOL);
@property(nonatomic, copy) void (^on_crash)(void);
@end

@implementation FnsNavigationDelegate

- (void)webViewWebContentProcessDidTerminate:(WKWebView*)webView {
    (void)webView;
    if (self.on_crash != nil) {
        self.on_crash();
    }
}

// 外链交给系统浏览器，避免顶掉应用界面；app:// 与回环开发地址仍留在应用内。
- (void)webView:(WKWebView*)webView
    decidePolicyForNavigationAction:(WKNavigationAction*)navigationAction
                    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
    (void)webView;
    if (navigationAction.navigationType == WKNavigationTypeLinkActivated) {
        NSURL* url = navigationAction.request.URL;
        if (url != nil) {
            const std::string uri = cocoa_detail::to_utf8(url.absoluteString);
            if (fns::kernel::should_open_in_system_browser(uri)) {
                fns::kernel::Diagnostic::report(
                    self->diag, "navigation.intercepted", uri, "external_scheme",
                    fns::kernel::Diagnostic::navigation_intercepted(uri, "external_scheme"));
                [[NSWorkspace sharedWorkspace] openURL:url];
                decisionHandler(WKNavigationActionPolicyCancel);
                return;
            }
        }
    }
    decisionHandler(WKNavigationActionPolicyAllow);
}

- (void)webView:(WKWebView*)webView didFinishNavigation:(WKNavigation*)navigation {
    (void)webView;
    (void)navigation;
    if (self.on_finish != nil) {
        self.on_finish(YES);
    }
}

- (void)webView:(WKWebView*)webView
    didFailNavigation:(WKNavigation*)navigation
            withError:(NSError*)error {
    (void)webView;
    (void)navigation;
    (void)error;
    if (self.on_finish != nil) {
        self.on_finish(NO);
    }
}

- (void)webView:(WKWebView*)webView
    didFailProvisionalNavigation:(WKNavigation*)navigation
                       withError:(NSError*)error {
    (void)webView;
    (void)navigation;
    (void)error;
    if (self.on_finish != nil) {
        self.on_finish(NO);
    }
}

@end
