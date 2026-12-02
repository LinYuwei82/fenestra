#include "fns/kernel/diagnostic.h"

#include "fns/kernel/log.h"

namespace fns::kernel {
namespace {

// 从 URL 提取 origin（scheme://host[:port]）；无法解析时返回空串，不伪造。
std::string origin_of(std::string_view url) {
    const std::size_t scheme_end = url.find("://");
    if (scheme_end == std::string_view::npos) {
        return {};
    }
    const std::string_view rest = url.substr(scheme_end + 3);
    const std::size_t path_start = rest.find('/');
    const std::string_view authority =
        path_start == std::string_view::npos ? rest : rest.substr(0, path_start);
    if (authority.empty()) {
        return {};
    }
    return std::string(url.substr(0, scheme_end + 3)) + std::string(authority);
}

}  // namespace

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
               "仅 app://、about:、blob:、data:、file: 与回环开发地址可在应用内加载。"
               "外部地址按设计交给系统浏览器，无配置项可放行。";
    }
    return "该 URL 按默认策略交给系统浏览器打开；"
           "app://、about:、blob:、data:、file: 与回环开发地址会留在应用内加载。";
}

std::string Diagnostic::csp_violation(std::string_view url, std::string_view directive) {
    std::string detail = "页面内容被 Content Security Policy 拦截";
    if (!directive.empty()) {
        detail += "（违反指令：" + std::string(directive) + "）";
    }
    detail +=
        "。修复：在 Fenestra.toml 的 [security] allowed_connect_origins 或 "
        "RuntimeConfig::allowed_connect_origins 中";
    const std::string origin = origin_of(url);
    if (!origin.empty()) {
        detail += "加入 '" + origin + "'";
    } else {
        detail += "显式加入对应 origin";
    }
    detail += "；CSP 由内核注入，页面内无法绕过。";
    return detail;
}

std::string Diagnostic::asset_miss(std::string_view path) {
    (void)path;  // path 已随事件的 url 字段下发，文案不重复。
    return "资源未命中：已回退到站点 404.html（若存在），否则返回 404 文本。"
           "修复：确认文件位于 [build] frontend_dir 指向的目录"
           "（运行时对应 RuntimeConfig::asset_root），或已通过 fns embed 嵌入。";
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
