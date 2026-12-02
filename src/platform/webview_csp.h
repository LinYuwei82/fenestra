#pragma once

// CSP 违规采集：WebView2 与 WKWebView 共用的注入脚本与消息归一化。
// 两端都在文档创建时注入 securitypolicyviolation 监听；违规消息统一为
// "fnsCsp:{\"url\":...,\"directive\":...}" 文本（前缀用于在复用消息通道的
// 平台上区分 IPC 帧），由 try_report_csp_violation 上报为 csp.violated。
// WebKitGTK < 2.44 走 console-message 信号无需注入；>= 2.44 无可用钩子，
// 按约定留空不伪造。
#include <exception>
#include <string>
#include <string_view>

#include "fns/command_runtime.h"
#include "fns/kernel/diagnostic.h"

namespace fns::kernel::detail {

// 文档创建时注入：监听标准 securitypolicyviolation 事件，按宿主消息通道回传。
// WebView2 走 window.chrome.webview（fnsCsp: 前缀区分 IPC 帧），WKWebView 走
// 专用 fnsDiag message handler；不支持该通道的引擎上监听器无副作用。
inline constexpr std::string_view kCspViolationScript =
    R"js(window.addEventListener('securitypolicyviolation', function (e) {
  var payload = JSON.stringify({url: String(e.documentURI || ''), directive: String(e.violatedDirective || '')});
  if (window.chrome && window.chrome.webview && window.chrome.webview.postMessage) {
    window.chrome.webview.postMessage('fnsCsp:' + payload);
  } else if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.fnsDiag) {
    window.webkit.messageHandlers.fnsDiag.postMessage('fnsCsp:' + payload);
  }
});)js";

// 解析 fnsCsp: 消息并上报 csp.violated（reason=blocked_by_policy，directive
// 进入 hint）；非本框架消息返回 false，调用方继续既有 IPC 流程。载荷损坏
// 或字段缺失时吞掉消息（归属已确认），不进 IPC 也不伪造事件。
inline bool try_report_csp_violation(std::string_view text, const DiagnosticSink& sink) {
    constexpr std::string_view kPrefix = "fnsCsp:";
    if (text.substr(0, kPrefix.size()) != kPrefix) {
        return false;
    }
    const auto value = fns::Value::parse(text.substr(kPrefix.size()));
    if (!value.has_value()) {
        return true;
    }
    std::string url;
    std::string directive;
    try {
        auto view = value->view();
        url = view.require<std::string>("url");
        directive = view.require<std::string>("directive");
    } catch (const std::exception&) {
        return true;
    }
    Diagnostic::report(sink, "csp.violated", url, "blocked_by_policy",
                       Diagnostic::csp_violation(url, directive));
    return true;
}

}  // namespace fns::kernel::detail
