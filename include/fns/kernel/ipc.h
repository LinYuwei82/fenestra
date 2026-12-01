#pragma once

#include <string>
#include <string_view>

#include "fns/kernel/status.h"

namespace fns::kernel {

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

}  // namespace fns::kernel
