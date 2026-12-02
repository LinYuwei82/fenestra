#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace fns::kernel {

// 统一诊断文案：错误信息三要素 = 发生了什么 + 具体哪个值 + 改哪个配置字段。
// 文案面向前端与开发者，只暴露能力名 / URL / 配置字段等必要信息，
// 不得包含内部路径、栈或环境细节。各失败路径经此产出 detail，
// 而不是各处手写字符串，避免风格漂移。
//
// 结构化事件约定（platform/kernel 共用）：
//   事件名：navigation.intercepted / csp.violated / asset.miss
//   字段：{"url", "reason", "hint"}；reason 用枚举字符串
//   （external_scheme / blocked_by_policy / fallback_404 / not_found /
//   renderer_console），前端据此判断是否展示；hint 直接复用本类文案。
//   平台拿不到的信息留空，不伪造。
//
// 前端推送：三类事件在落 JSONL 的同时，可经 DiagnosticSink 转发给页面
// （WebView::on_diagnostic 注册，由 IpcBridge::emit_diagnostic 投递）；
// 展示与否由应用层决定，框架只负责上报。JSONL 日志不依赖 sink，始终保留。
using DiagnosticSink = std::function<void(std::string_view event, std::string_view url,
                                          std::string_view reason, std::string_view hint)>;

class Diagnostic {
   public:
    Diagnostic() = delete;

    // 能力拒绝：说明被拒的 capability 并给出两种修复路径
    // （Fenestra.toml [permissions] allow 或 runtime.security().allow）。
    // 返回值已做 JSON 转义，可直接嵌入 Error 帧 detail 字段。
    static std::string forbidden(std::string_view capability);

    // 导航拦截说明：external_scheme（交给系统浏览器，属预期行为）或
    // blocked_by_policy（弹窗被拦截）。返回原始文本，未转义。
    static std::string navigation_intercepted(std::string_view url, std::string_view reason);

    // CSP 拦截说明：directive 由平台提供（拿不到时留空）。返回原始文本，未转义。
    static std::string csp_violation(std::string_view url, std::string_view directive);

    // 资源未命中说明：回退 404.html 或直接 404。返回原始文本，未转义。
    static std::string asset_miss(std::string_view path);

    // 统一结构化事件出口：log_info(event, {"url":...,"reason":...,"hint":...})。
    // hint 为空时不输出该字段。
    static void log_event(std::string_view event, std::string_view url, std::string_view reason,
                          std::string_view hint);

    // 统一诊断上报：无条件落 JSONL；sink 非空时把同一事件转发给前端。
    // 可在平台回调线程直接调用；sink 实现方负责线程切换。
    static void report(const DiagnosticSink& sink, std::string_view event, std::string_view url,
                       std::string_view reason, std::string_view hint);
};

}  // namespace fns::kernel
