#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

using SubscriptionId = std::uint64_t;
using EventHandler = std::function<void(std::string_view)>;

// 主题订阅总线：发布时先复制处理器列表，允许回调内安全退订。
class EventBus {
   public:
    EventBus() = default;
    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    // 订阅主题，返回可用于退订的非零 ID。
    SubscriptionId subscribe(std::string topic, EventHandler handler);

    // 退订成功返回 true；ID 不存在返回 false。
    bool unsubscribe(SubscriptionId id);

    // 以 payload 调用该主题下所有处理器。
    void publish(std::string_view topic, std::string_view payload) const;

    std::size_t subscriber_count(std::string_view topic) const;

   private:
    struct Entry {
        SubscriptionId id = 0;
        std::string topic;
        EventHandler handler;
    };

    std::vector<Entry> entries_;
    SubscriptionId next_id_ = 1;
    mutable std::mutex mutex_;
};

}  // namespace fns::kernel
