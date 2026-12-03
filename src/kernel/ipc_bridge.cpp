#include "fns/kernel/ipc.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/ipc/base64.h"
#include "fns/ipc/frame_codec.h"
#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
#include "fns/kernel/crash.h"
#include "fns/kernel/diagnostic.h"
#include "fns/kernel/event.h"
#include "fns/kernel/log.h"
#include "fns/kernel/metrics.h"
#include "fns/kernel/security.h"
#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"

namespace fns::kernel {
namespace {

constexpr std::string_view kBadRequest = "bad_request";

// 最小 IPC 桥：Base64 文本 -> 二进制帧 -> 能力校验 -> 命令注册表 -> 帧回包。
// Worker 命令交给 CommandExecutor 异步执行，结果经 post_to_ui 回到 UI 线程。
class KernelIpcBridge final : public IpcBridge {
   public:
    using PostToUi = std::function<void(std::function<void()>)>;

    KernelIpcBridge(CommandRegistry& commands, CapabilityPolicy& security, EventBus& events,
                    WebView& webview, CommandExecutor* executor, PostToUi post_to_ui,
                    std::optional<std::size_t> window_index, Runtime* runtime)
        : commands_(commands),
          security_(security),
          events_(events),
          webview_(webview),
          executor_(executor),
          post_to_ui_(std::move(post_to_ui)),
          window_index_(window_index),
          runtime_(runtime),
          alive_(std::make_shared<std::atomic<bool>>(true)) {
        // 回调只捕获 this；桥的声明顺序保证其先于 WebView 销毁。
        webview_.on_message([this](std::string_view raw) { handle(raw); });
    }

    ~KernelIpcBridge() override {
        // 工作线程可能仍在执行：置位后再让已投递的回调自行退出。
        alive_->store(false);
    }

    Result<InvokeResponse> invoke(const InvokeRequest& request) override {
        auto result = dispatch(request.method, request.payload);
        if (!result) {
            return std::unexpected(result.error().code);
        }
        return InvokeResponse{true, std::move(*result)};
    }

    void emit_event(std::string_view topic, std::string_view payload) override {
        // 先投递内核订阅者，再把事件帧回传给页面。
        events_.publish(topic, payload);
        send_frame(ipc::FrameType::Event, 0, topic, payload);
    }

    void send_event(std::string_view topic, std::string_view payload) override {
        // 仅回传事件帧给页面；EventBus 由调用方 publish 一次，避免多窗口重复投递。
        deliver_event(std::string(topic), std::string(payload), false);
    }

    void emit_diagnostic(std::string_view event, std::string_view url, std::string_view reason,
                         std::string_view hint) override {
        // 载荷与 JSONL 字段对称：url/reason 恒有，hint 为空时省略。
        std::string payload =
            "{\"url\":\"" + json_escape(url) + "\",\"reason\":\"" + json_escape(reason) + "\"";
        if (!hint.empty()) {
            payload += ",\"hint\":\"" + json_escape(hint) + "\"";
        }
        payload += "}";
        deliver_event(std::string(event), std::move(payload), true);
    }

   private:
    // publish + 事件帧回传整体切到 UI 线程：publish 本身线程安全，但
    // post_text 受平台引擎线程模型约束（与 Worker 回包共用 post_to_ui 管线）。
    // alive 标记保证迟到的投递在桥销毁后安全退出。
    void deliver_event(std::string topic, std::string payload, bool publish) {
        auto deliver = [this, alive = alive_, topic = std::move(topic),
                        payload = std::move(payload), publish] {
            if (!alive->load()) {
                return;
            }
            if (publish) {
                events_.publish(topic, payload);
            }
            send_frame(ipc::FrameType::Event, 0, topic, payload);
        };
        if (post_to_ui_) {
            post_to_ui_(std::move(deliver));
        } else {
            deliver();
        }
    }

    // 先查命令再判能力：未知命令一律 NotFound；空能力视为公开命令直接放行。
    CommandResult dispatch(std::string_view method, std::string_view payload) const {
        const CommandDescriptor* descriptor = commands_.find(method);
        if (descriptor == nullptr) {
            return std::unexpected(Status::NotFound);
        }
        if (!descriptor->capability.empty() && !security_.is_allowed(descriptor->capability)) {
            return std::unexpected(Status::Forbidden);
        }
        return commands_.invoke(method, payload, window_index_);
    }

    void handle(std::string_view raw) {
        const auto bytes = ipc::base64_decode(raw);
        if (!bytes) {
            reject();
            return;
        }
        const auto frame = ipc::decode(*bytes);
        if (!frame) {
            reject();
            return;
        }
        if (frame->type == ipc::FrameType::Cancel) {
            metrics().increment("ipc.cancel");
            if (executor_ != nullptr) {
                (void)executor_->cancel(frame->id);
            }
            return;
        }
        if (frame->type != ipc::FrameType::Invoke) {
            reject();
            return;
        }
        handle_invoke(*frame);
    }

    void handle_invoke(const ipc::FrameView& frame) {
        metrics().increment("ipc.invoke");
        const auto payload = std::string_view(reinterpret_cast<const char*>(frame.payload.data()),
                                              frame.payload.size());
        const CommandDescriptor* descriptor = commands_.find(frame.method);
        if (descriptor == nullptr) {
            fail(frame.id, Status::NotFound);
            return;
        }
        if (!descriptor->capability.empty() && !security_.is_allowed(descriptor->capability)) {
            fail(frame.id, Status::Forbidden, Diagnostic::forbidden(descriptor->capability));
            return;
        }

        // 崩溃报告据此还原崩溃前最后执行的命令。
        record_recent_command(frame.method);

        // 默认异步：Worker 命令进入线程池；sync_ok 的快速命令与 Main 命令留在当前线程。
        if (descriptor->exec_on == ExecOn::Worker && !descriptor->sync_ok && executor_ != nullptr) {
            submit_worker(frame.id, std::string(frame.method), *descriptor, payload, window_index_);
            return;
        }

        const auto result = dispatch(frame.method, payload);
        if (!result) {
            fail(frame.id, result.error().code, result.error().detail);
            return;
        }
        send_frame(ipc::FrameType::Response, frame.id, {}, *result);
    }

    // 复制处理器后提交到线程池；结果与取消/超时统一走 send_outcome。
    void submit_worker(std::uint32_t id, std::string name, const CommandDescriptor& descriptor,
                       std::string_view payload, std::optional<std::size_t> window_index) {
        CommandHandler handler = descriptor.handler;
        std::string body(payload);
        std::string command_name(name);
        auto alive = alive_;
        auto post = post_to_ui_;
        Runtime* runtime = runtime_;
        KernelIpcBridge* self = this;

        executor_->submit(
            id, std::move(name),
            [handler = std::move(handler), body = std::move(body),
             command_name = std::move(command_name), window_index,
             runtime](std::stop_token cancel) -> CommandResult {
                if (!handler) {
                    return std::unexpected(Status::NotFound);
                }
                try {
                    // Worker 不经过 CommandRegistry::invoke，需在本线程恢复完整来源上下文。
                    CommandContextScope scope(CommandContext{runtime, window_index, cancel});
                    return handler(body);
                } catch (const std::exception& e) {
                    return std::unexpected(CommandError{
                        Status::Failed,
                        "command \"" + command_name + "\" handler threw: " + e.what()});
                } catch (...) {
                    return std::unexpected(CommandError{
                        Status::Failed, "command \"" + command_name +
                             "\" handler threw a non-standard exception"});
                }
            },
            // interactive 命令豁免超时：等待用户操作属正常时长，取消仍走 Cancel 帧。
            descriptor.interactive ? 0 : descriptor.timeout_ms, descriptor.serial,
            [self, alive, post](std::uint32_t request_id, CommandState state,
                                std::string_view outcome) {
                if (!alive->load()) {
                    return;
                }
                auto deliver = [self, alive, request_id, state, text = std::string(outcome)] {
                    if (!alive->load()) {
                        return;
                    }
                    self->send_outcome(request_id, state, text);
                };
                if (post) {
                    post(std::move(deliver));
                } else {
                    deliver();
                }
            });
    }

    void send_outcome(std::uint32_t id, CommandState state, std::string_view payload) {
        switch (state) {
            case CommandState::Responded:
                send_frame(ipc::FrameType::Response, id, {}, payload);
                break;
            case CommandState::Failed:
                // payload 已由执行器统一构造为 {"code":...} 错误信封。
                metrics().increment("ipc.error");
                log_warn("ipc.error", payload);
                send_frame(ipc::FrameType::Error, id, {}, payload);
                break;
            case CommandState::Cancelled:
                send_frame(ipc::FrameType::Error, id, {}, make_error_envelope("cancelled"));
                break;
            case CommandState::TimedOut:
                metrics().increment("ipc.timeout");
                log_warn("ipc.timeout");
                send_frame(ipc::FrameType::Error, id, {}, make_error_envelope("timed_out"));
                break;
            case CommandState::Pending:
            case CommandState::Running:
                break;
        }
    }

    // 所有失败回包统一走错误信封；detail 由信封构造点转义。
    void fail(std::uint32_t id, Status status, std::string_view detail = {}) {
        metrics().increment("ipc.error");
        const std::string envelope = make_error_envelope(status_name(status), detail);
        log_warn("ipc.error", envelope);
        send_frame(ipc::FrameType::Error, id, {}, envelope);
    }

    // 非法 Base64 或非法帧：回 bad_request 信封并计入指标，不进入命令分发。
    void reject() {
        metrics().increment("ipc.bad_request");
        log_warn("ipc.bad_request");
        send_frame(ipc::FrameType::Error, 0, {}, make_error_envelope(kBadRequest));
    }

    // 编码为二进制帧，再以 Base64 文本经 WebView 文本通道发出。
    // 帧缓冲必须是本地对象：send_frame 会被工作线程与主线程并发调用。
    void send_frame(ipc::FrameType type, std::uint32_t id, std::string_view method,
                    std::string_view payload) {
        const ipc::FrameView frame{
            type, 0, id, method,
            std::span<const std::byte>(reinterpret_cast<const std::byte*>(payload.data()),
                                       payload.size())};
        std::vector<std::byte> buffer(ipc::encoded_size(frame));
        const auto written = ipc::encode(buffer, frame);
        if (!written) {
            return;
        }
        const std::size_t size = static_cast<std::size_t>(*written);
        const auto bytes = std::span<const std::byte>(buffer.data(), size);
        webview_.post_text(ipc::base64_encode(bytes));
    }

    CommandRegistry& commands_;
    CapabilityPolicy& security_;
    EventBus& events_;
    WebView& webview_;
    CommandExecutor* executor_ = nullptr;
    PostToUi post_to_ui_;
    std::optional<std::size_t> window_index_;
    Runtime* runtime_ = nullptr;
    std::shared_ptr<std::atomic<bool>> alive_;
};

}  // namespace

std::unique_ptr<IpcBridge> make_kernel_ipc_bridge(
    CommandRegistry& commands, CapabilityPolicy& security, EventBus& events, WebView& webview,
    CommandExecutor* executor, std::function<void(std::function<void()>)> post_to_ui,
    std::optional<std::size_t> window_index, Runtime* runtime) {
    return std::make_unique<KernelIpcBridge>(commands, security, events, webview, executor,
                                             std::move(post_to_ui), window_index, runtime);
}

}  // namespace fns::kernel
