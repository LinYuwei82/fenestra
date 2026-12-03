#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "fns/kernel/status.h"

namespace fns::kernel {

class CommandRegistry;
class CapabilityPolicy;
class EventBus;
class WebView;
class CommandExecutor;
class Runtime;

// 一次前端到后端的调用请求。payload 为线格式（v1 为 JSON 文本）。
struct InvokeRequest {
    std::string method;
    std::string payload;
};

// 后端返回给前端的调用结果。
struct InvokeResponse {
    bool ok = false;
    std::string payload;
};

// IPC 最小通路接口：前端 invoke -> 后端命令 -> 返回值。
// 具体帧编解码由 fns/ipc 负责，本接口只描述内核侧语义。
class IpcBridge {
   public:
    virtual ~IpcBridge() = default;

    virtual Result<InvokeResponse> invoke(const InvokeRequest& request) = 0;
    virtual void emit_event(std::string_view topic, std::string_view payload) = 0;

    // 仅把事件帧回传给页面，不投递 EventBus。多窗口场景内核主题由调用方
    // publish 一次（内核订阅者只收一份），再对每个窗口的桥各调一次本方法。
    // 实现必须把投递切回 UI 线程并带存活标记（与 emit_diagnostic 相同约束）。
    virtual void send_event(std::string_view topic, std::string_view payload) = 0;

    // 诊断事件推前端：JSONL 由调用点（Diagnostic::report）负责，本方法只负责
    // publish + 事件帧回传。实现必须把投递切回 UI 线程（平台 post_text 的
    // 线程模型约束），载荷为 {"url","reason","hint"?} JSON。
    virtual void emit_diagnostic(std::string_view event, std::string_view url,
                                 std::string_view reason, std::string_view hint) = 0;
};

// 创建内核侧最小 IPC 桥：接管 WebView 的前端消息并转发到命令注册表。
// 命令能力由 security 判定；emit_event 同时投递到 events 并回传页面。
// executor 非空时 Worker 命令异步执行；post_to_ui 把结果回调切回 UI 线程
// （为空时直接在当前线程回调，仅建议在测试或单线程平台使用）。
// runtime 为宿主实例（Runtime 构造时传入），Worker 命令上下文经它取回宿主；
// 测试等无宿主场景可留空。
std::unique_ptr<IpcBridge> make_kernel_ipc_bridge(
    CommandRegistry& commands, CapabilityPolicy& security, EventBus& events, WebView& webview,
    CommandExecutor* executor = nullptr,
    std::function<void(std::function<void()>)> post_to_ui = {},
    std::optional<std::size_t> window_index = std::nullopt, Runtime* runtime = nullptr);

}  // namespace fns::kernel
