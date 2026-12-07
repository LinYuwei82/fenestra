#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/manifest.h"

namespace fns::updater {

// 事件种类。对齐 electron-updater 的事件面，但按本模块的真实阶段拆分：
// Applying／Applied 是 v2 才有的格子（v1 不执行安装器）。
enum class UpdateEventKind : std::uint8_t {
    Checking,          // 一次检查开始（网络动作之前）
    UpToDate,          // 检查完成且没有可更新的版本
    Available,         // 检查完成且拿到过信任根的候选版本
    DownloadProgress,  // 已落盘字节推进
    Downloaded,        // 成品已原子落盘且摘要核对通过
    Applying,          // 已进入 apply（pre_apply 放行之后）
    Applied,           // 安装完成
    Cancelled,         // 本次更新被宿主／用户中止（stop_token 命中或 pre_apply 否决）
    Error,             // 任一阶段失败
};

constexpr std::string_view to_string(UpdateEventKind kind) noexcept {
    switch (kind) {
        case UpdateEventKind::Checking:
            return "checking";
        case UpdateEventKind::UpToDate:
            return "up-to-date";
        case UpdateEventKind::Available:
            return "available";
        case UpdateEventKind::DownloadProgress:
            return "download-progress";
        case UpdateEventKind::Downloaded:
            return "downloaded";
        case UpdateEventKind::Applying:
            return "applying";
        case UpdateEventKind::Applied:
            return "applied";
        case UpdateEventKind::Cancelled:
            return "update-cancelled";
        case UpdateEventKind::Error:
            return "error";
    }
    return "unknown";
}

// 事件负载：按 kind 取用对应字段，其余字段留默认值。
// 约定——Available／Downloaded 带 info；DownloadProgress 带 received／total；
// Downloaded／Applying／Applied／Cancelled 带 package；Error 带 error。
// Cancelled 与 Error 互斥：中止不是失败，游标与待装标记都不动，宿主不应据此退避。
struct UpdateEvent {
    UpdateEventKind kind = UpdateEventKind::Checking;
    std::optional<UpdateInfo> info;
    std::uint64_t received = 0;
    std::uint64_t total = 0;
    std::optional<UpdateError> error;
    std::filesystem::path package;
};

// 订阅表。语义（用例逐条钉住）：
//   • emit 在锁外按订阅顺序回调，处理函数内部可再订阅／退订（不自锁）；
//   • 退订之后不再收到任何事件；句柄析构即退订；
//   • 单个处理函数抛异常＝沿调用栈上抛，本表不做静默吞掉（宿主自己兜）。
class UpdateEventBus {
   public:
    using Handler = std::function<void(const UpdateEvent&)>;

    class Subscription {
       public:
        Subscription(UpdateEventBus* bus, std::uint64_t id) : bus_(bus), id_(id) {}
        Subscription(const Subscription&) = delete;
        Subscription& operator=(const Subscription&) = delete;
        // 析构即退订（RAII）：宿主可以让句柄出作用域来停止接收。
        ~Subscription();

        // 提前退订（幂等）。返回 true＝本次真的摘掉了一条。
        bool unsubscribe();
        std::uint64_t id() const noexcept { return id_; }

       private:
        UpdateEventBus* bus_;
        std::uint64_t id_;
    };

    // 返回共享句柄：宿主想长期留着就持 shared_ptr，想自动退订就让它出作用域。
    std::shared_ptr<Subscription> subscribe(Handler handler);

    void emit(const UpdateEvent& event);

    std::size_t subscriber_count() const;

   private:
    // 嵌套类即成员，天然有外围类访问权，无需 friend。返回 true＝真的摘掉了一条。
    bool remove(std::uint64_t id);

    mutable std::mutex mu_;
    std::vector<std::pair<std::uint64_t, Handler>> handlers_;
    std::uint64_t next_id_ = 1;
};

}  // namespace fns::updater
