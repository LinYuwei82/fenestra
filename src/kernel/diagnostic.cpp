#include "fns/kernel/diagnostic.h"

#include "fns/kernel/log.h"

namespace fns::kernel {

std::string Diagnostic::forbidden(std::string_view capability) {
    // forbidden 的返回值直接嵌入 JSON 信封，capability 名须转义。
    const std::string name = json_escape(capability);
    return "capability '" + name +
           "' 被拒绝：当前 runtime 未授予该能力。"
           "修复：在 Fenestra.toml 的 [permissions] allow 中加入 '" +
           name + "'，或运行时调用 security().allow('" + name + "')。";
}

std::string Diagnostic::navigation_intercepted(std::string_view url, std::string_view reason) {
    (void)url;
    if (reason == "blocked_by_policy") {
        return "该 URL 触发的弹窗/新窗口被策略拦截；"
               "仅 app://、about:、blob:、data:、file: 与回环开发地址可在应用内加载。";
    }
    return "该 URL 按默认策略交给系统浏览器打开；"
           "app://、about:、blob:、data:、file: 与回环开发地址会留在应用内加载。";
}

std::string Diagnostic::csp_violation(std::string_view url, std::string_view directive) {
    (void)url;
    std::string detail = "页面内容被 Content Security Policy 拦截";
    if (!directive.empty()) {
        detail += "（违反指令：" + std::string(directive) + "）";
    }
    detail +=
        "。修复：如需访问外部接口，在 RuntimeConfig::allowed_connect_origins 中"
        "显式加入该 origin；CSP 由内核注入，页面内无法绕过。";
    return detail;
}

std::string Diagnostic::asset_miss(std::string_view path) {
    (void)path;
    return "资源未命中：已回退到站点 404.html（若存在），否则返回 404 文本。"
           "请检查 asset_root 目录或 fns embed 嵌入清单中是否包含该路径。";
}

void Diagnostic::log_event(std::string_view event, std::string_view url, std::string_view reason,
                           std::string_view hint) {
    std::string fields =
        "\"url\":\"" + json_escape(url) + "\",\"reason\":\"" + json_escape(reason) + "\"";
    if (!hint.empty()) {
        fields += ",\"hint\":\"" + json_escape(hint) + "\"";
    }
    log_info(event, fields);
}

void Diagnostic::report(const DiagnosticSink& sink, std::string_view event, std::string_view url,
                        std::string_view reason, std::string_view hint) {
    // JSONL 是诊断事件的唯一持久出口，不依赖前端 sink 是否注册。
    log_event(event, url, reason, hint);
    if (sink) {
        sink(event, url, reason, hint);
    }
}

}  // namespace fns::kernel
