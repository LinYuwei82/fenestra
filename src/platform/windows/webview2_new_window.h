#pragma once

// Windows 弹窗拦截：target="_blank" / window.open 统一走 url_policy 决策。
#include <windows.h>

#include <WebView2.h>

#include <shellapi.h>
#include <wrl/client.h>
#include <wrl/event.h>

#include <string>

#include "fns/kernel/diagnostic.h"
#include "webview2_navigation.h"
#include "win32_util.h"

namespace fns::kernel::win32_detail {

// 用户触发的 http(s) 外链与 mailto:/tel: 交给系统浏览器，避免顶掉应用界面。
// document_404_uri 非空时在每次导航开始时清空 404 回退标记。
inline bool install_external_navigation_guard(ICoreWebView2* webview, EventRegistrationToken& token,
                                              std::string* document_404_uri,
                                              DiagnosticSink diag = {}) {
    if (webview == nullptr) {
        return false;
    }
    return SUCCEEDED(webview->add_NavigationStarting(
        Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
            [document_404_uri, diag](ICoreWebView2*,
                                     ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                // 每次导航重新统计 404 回退状态，避免上一次的标记影响本次结果。
                if (document_404_uri != nullptr) {
                    document_404_uri->clear();
                }
                if (args == nullptr) {
                    return S_OK;
                }
                BOOL user_initiated = FALSE;
                (void)args->get_IsUserInitiated(&user_initiated);
                LPWSTR raw = nullptr;
                if (FAILED(args->get_Uri(&raw)) || raw == nullptr) {
                    return S_OK;
                }
                const std::string uri = utf16_to_utf8(raw);
                CoTaskMemFree(raw);
                if (user_initiated != FALSE && should_open_in_system_browser(uri)) {
                    Diagnostic::report(diag, "navigation.intercepted", uri, "external_scheme",
                                       Diagnostic::navigation_intercepted(uri, "external_scheme"));
                    (void)args->put_Cancel(TRUE);
                    const std::wstring wide = utf8_to_utf16(uri);
                    (void)ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr,
                                        SW_SHOWNORMAL);
                }
                return S_OK;
            })
            .Get(),
        &token));
}

// 外链交给系统浏览器，其余目标一律 Handled=TRUE 拦截，避免额外弹窗。
inline bool install_new_window_interception(ICoreWebView2* webview, EventRegistrationToken& token,
                                            DiagnosticSink diag = {}) {
    if (webview == nullptr) {
        return false;
    }
    return SUCCEEDED(webview->add_NewWindowRequested(
        Microsoft::WRL::Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [diag](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                if (args == nullptr) {
                    return S_OK;
                }
                LPWSTR raw = nullptr;
                if (SUCCEEDED(args->get_Uri(&raw)) && raw != nullptr) {
                    const std::string uri = utf16_to_utf8(raw);
                    CoTaskMemFree(raw);
                    if (new_window_action(uri) == NewWindowAction::OpenInSystemBrowser) {
                        Diagnostic::report(
                            diag, "navigation.intercepted", uri, "external_scheme",
                            Diagnostic::navigation_intercepted(uri, "external_scheme"));
                        const std::wstring wide = utf8_to_utf16(uri);
                        (void)ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr,
                                            SW_SHOWNORMAL);
                    } else {
                        Diagnostic::report(
                            diag, "navigation.intercepted", uri, "blocked_by_policy",
                            Diagnostic::navigation_intercepted(uri, "blocked_by_policy"));
                    }
                }
                (void)args->put_Handled(TRUE);
                return S_OK;
            })
            .Get(),
        &token));
}

}  // namespace fns::kernel::win32_detail
