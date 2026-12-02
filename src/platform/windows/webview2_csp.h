#pragma once

// WebView2 侧 CSP 违规采集与前端消息通道安装（脚本与归一化见 webview_csp.h）。
#include <WebView2.h>
#include <wrl.h>

#include <functional>
#include <string>

#include "../webview_csp.h"
#include "win32_util.h"

namespace fns::kernel::win32_detail {

// 文档创建即注入 securitypolicyviolation 监听，覆盖首帧加载期间触发的违规；
// 注入对所有后续导航自动生效，无需保留完成回调。
inline void install_csp_collector(ICoreWebView2* webview) {
    if (webview == nullptr) {
        return;
    }
    (void)webview->AddScriptToExecuteOnDocumentCreated(
        utf8_to_utf16(std::string(detail::kCspViolationScript)).c_str(),
        Microsoft::WRL::Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
            [](HRESULT, LPCWSTR) { return S_OK; })
            .Get());
}

// 前端消息通道：IPC 走纯文本帧，非字符串消息回退到 JSON 文本（调试旧页面）。
// fnsCsp: 前缀是 CSP 违规消息，归一化为诊断事件后不再进 IPC。回调按引用
// 捕获宿主成员，注册 token 在宿主 teardown 时摘除，生命周期由宿主保证。
inline void install_message_channel(ICoreWebView2* webview, EventRegistrationToken& token,
                                    const MessageCallback& message_cb,
                                    const DiagnosticSink& diagnostic_cb) {
    (void)webview->add_WebMessageReceived(
        Microsoft::WRL::Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [&message_cb, &diagnostic_cb](
                ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                LPWSTR raw = nullptr;
                if (args == nullptr) {
                    return S_OK;
                }
                const bool plain =
                    SUCCEEDED(args->TryGetWebMessageAsString(&raw)) && raw != nullptr;
                if (!plain) {
                    raw = nullptr;
                    (void)args->get_WebMessageAsJson(&raw);
                }
                if (raw != nullptr) {
                    const std::string text = utf16_to_utf8(raw);
                    CoTaskMemFree(raw);
                    if (detail::try_report_csp_violation(text, diagnostic_cb)) {
                        return S_OK;
                    }
                    if (message_cb) {
                        message_cb(text);
                    }
                }
                return S_OK;
            })
            .Get(),
        &token);
}

}  // namespace fns::kernel::win32_detail
