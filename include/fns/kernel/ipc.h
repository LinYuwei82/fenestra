#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "fns/kernel/status.h"

namespace fns::kernel {

class CommandRegistry;
class CapabilityPolicy;
class EventBus;
class WebView;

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
};

// 创建内核侧最小 IPC 桥：接管 WebView 的前端消息并转发到命令注册表。
// 命令能力由 security 判定；emit_event 同时投递到 events 并回传页面。
std::unique_ptr<IpcBridge> make_kernel_ipc_bridge(CommandRegistry& commands,
                                                  CapabilityPolicy& security, EventBus& events,
                                                  WebView& webview);

}  // namespace fns::kernel
