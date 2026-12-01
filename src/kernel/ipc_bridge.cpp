#include "fns/kernel/ipc.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/ipc/base64.h"
#include "fns/ipc/frame_codec.h"
#include "fns/kernel/command.h"
#include "fns/kernel/event.h"
#include "fns/kernel/log.h"
#include "fns/kernel/metrics.h"
#include "fns/kernel/security.h"
#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"

namespace fns::kernel {
namespace {

// 内核状态码到线格式错误码的映射；仅 Forbidden/NotFound 可区分，其余统一 failed。
std::string_view error_code(Status status) noexcept {
    if (status == Status::Forbidden) {
        return "forbidden";
    }
    return status == Status::NotFound ? "not_found" : "failed";
}

constexpr std::string_view kBadRequest = "bad_request";

// 最小 IPC 桥：Base64 文本 -> 二进制帧 -> 能力校验 -> 命令注册表 -> 帧回包。
class KernelIpcBridge final : public IpcBridge {
   public:
    KernelIpcBridge(CommandRegistry& commands, CapabilityPolicy& security, EventBus& events,
                    WebView& webview)
        : commands_(commands), security_(security), events_(events), webview_(webview) {
        // 回调只捕获 this；桥的声明顺序保证其先于 WebView 销毁。
        webview_.on_message([this](std::string_view raw) { handle(raw); });
    }

    Result<InvokeResponse> invoke(const InvokeRequest& request) override {
        auto result = dispatch(request.method, request.payload);
        if (!result) {
            return std::unexpected(result.error());
        }
        return InvokeResponse{true, std::move(*result)};
    }

    void emit_event(std::string_view topic, std::string_view payload) override {
        // 先投递内核订阅者，再把事件帧回传给页面。
        events_.publish(topic, payload);
        send_frame(ipc::FrameType::Event, 0, topic, payload);
    }

   private:
    // 先查命令再判能力：未知命令一律 NotFound；空能力视为公开命令直接放行。
    Result<std::string> dispatch(std::string_view method, std::string_view payload) const {
        const CommandDescriptor* descriptor = commands_.find(method);
        if (descriptor == nullptr) {
            return std::unexpected(Status::NotFound);
        }
        if (!descriptor->capability.empty() && !security_.is_allowed(descriptor->capability)) {
            return std::unexpected(Status::Forbidden);
        }
        return commands_.invoke(method, payload);
    }

    void handle(std::string_view raw) {
        const auto bytes = ipc::base64_decode(raw);
        if (!bytes) {
            reject();
            return;
        }
        const auto frame = ipc::decode(*bytes);
        if (!frame || frame->type != ipc::FrameType::Invoke) {
            reject();
            return;
        }

        metrics().increment("ipc.invoke");
        const auto payload = std::string_view(reinterpret_cast<const char*>(frame->payload.data()),
                                              frame->payload.size());
        const auto result = dispatch(frame->method, payload);
        if (!result) {
            metrics().increment("ipc.error");
            log_warn("ipc.error", "\"code\":\"" + std::string(error_code(result.error())) + "\"");
            send_frame(ipc::FrameType::Error, frame->id, {}, error_code(result.error()));
            return;
        }
        send_frame(ipc::FrameType::Response, frame->id, {}, *result);
    }

    // 非法 Base64 或非法帧：回 bad_request 并计入指标，不进入命令分发。
    void reject() {
        metrics().increment("ipc.bad_request");
        log_warn("ipc.bad_request");
        send_frame(ipc::FrameType::Error, 0, {}, kBadRequest);
    }

    // 编码为二进制帧，再以 Base64 文本经 WebView 文本通道发出。
    // encode_buffer_ 复用，避免每条响应都分配帧缓冲。
    void send_frame(ipc::FrameType type, std::uint32_t id, std::string_view method,
                    std::string_view payload) {
        const ipc::FrameView frame{
            type, 0, id, method,
            std::span<const std::byte>(reinterpret_cast<const std::byte*>(payload.data()),
                                       payload.size())};
        encode_buffer_.resize(ipc::encoded_size(frame));
        const auto written = ipc::encode(encode_buffer_, frame);
        if (!written) {
            return;
        }
        const std::size_t size = static_cast<std::size_t>(*written);
        const auto bytes = std::span<const std::byte>(encode_buffer_.data(), size);
        webview_.post_text(ipc::base64_encode(bytes));
    }

    CommandRegistry& commands_;
    CapabilityPolicy& security_;
    EventBus& events_;
    WebView& webview_;
    std::vector<std::byte> encode_buffer_;
};

}  // namespace

std::unique_ptr<IpcBridge> make_kernel_ipc_bridge(CommandRegistry& commands,
                                                  CapabilityPolicy& security, EventBus& events,
                                                  WebView& webview) {
    return std::make_unique<KernelIpcBridge>(commands, security, events, webview);
}

}  // namespace fns::kernel
