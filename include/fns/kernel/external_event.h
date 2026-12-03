// 外部事件统一模型（深链接 / 文件打开 / 二次实例参数）——内核内部类型，不暴露给前端。
// 见 docs/external-events.md（issue #6 Phase A）。三条外部链路经此归一后走同一条
// publish_external_event 管线：目标选择统一（external_open_target_window）、
// pending 缓冲统一（ExternalEventPending）、投递范围统一（定向单窗 + EventBus 恰 publish 一次）。
#pragma once

#include <cstddef>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace fns::kernel {

// 事件语义类别。pending 缓冲与幂等判据都按此分桶。
enum class ExternalEventKind {
    DeepLink,     // 单条深链接 URL。
    FileOpen,     // 一批绝对路径。
    ArgvForward,  // 二次实例转发的完整参数快照（原始批）。
};

// 事件来源。仅用于诊断日志与来源区分，不改变投递逻辑。
enum class ExternalEventSource {
    NativeHandler,    // macOS AppleEvent 等原生运行期推送。
    StartupArgs,      // 本进程冷启动命令行。
    InstanceChannel,  // 单实例转发通道收到的参数批。
};

struct ExternalEvent {
    ExternalEventKind kind = ExternalEventKind::ArgvForward;
    // DeepLink：恰一条 URL；FileOpen：绝对路径列表；ArgvForward：完整参数数组。
    std::vector<std::string> payload;
    ExternalEventSource source = ExternalEventSource::StartupArgs;
};

// 每 kind 的待处理缓冲上限（事件条数：DeepLink 按条、FileOpen/ArgvForward 按批）。
// 超出丢弃最旧并告警，不静默、不阻塞实时投递。见 §4。
inline constexpr std::size_t kExternalPendingCapPerKind = 32;

// 归一化扩展名：小写、去前导点。空串原样返回。用于把 FileAssociation
// 注册清单（带点，如 ".md"）与 RuntimeConfig.openable_extensions（应用自填）
// 合并到同一比较空间。见 §10.2。
std::string normalize_extension(std::string_view extension);

// kind 的稳定短名，用于日志 topic（external.pending_overflow 等）。
const char* external_event_kind_name(ExternalEventKind kind) noexcept;

// 冷启动页面就绪前的外部事件缓冲：按 kind 分桶、每桶独立 drained 标志与互斥锁。
// 取代原 Runtime 的 pending_documents_ / documents_drained_（无锁、无界、只覆盖文档）。
// 语义（§4）：drained 未置位时事件既照常实时投递也入缓冲；置位后只投递不入缓冲——
// 保持"取走之后不重复打开"。监听注册后至 take 前的窗口内事件会既实时送达又在 take 时
// 重放一次，消费实时事件与 pending 的应用需按 payload 幂等。
class ExternalEventPending {
   public:
    // 入队一条事件；返回被丢弃的最旧批数（>0 时调用方应告警）。溢出丢最旧，不静默。
    // 仅当该 kind 尚未 drained 时入缓冲。
    std::size_t offer(const ExternalEvent& event);

    // 标记某 kind 已就绪：此后该 kind 不再入缓冲。读后即清与置位由 take 完成。
    void mark_drained(ExternalEventKind kind);

    // 取走指定 kind 的缓冲并置其 drained；nullopt 表示取走全部 kind。
    // 返回按 kind 稳定序（DeepLink→FileOpen→ArgvForward）展开的事件列表。
    std::vector<ExternalEvent> take(std::optional<ExternalEventKind> kind);

    // 该 kind 是否已 drained（供兼容壳与测试断言）。
    bool is_drained(ExternalEventKind kind);

   private:
    struct Bucket {
        std::deque<std::vector<std::string>> batches;
        bool drained = false;
    };

    std::mutex mutex_;
    std::map<ExternalEventKind, Bucket> buckets_;
};

}  // namespace fns::kernel
