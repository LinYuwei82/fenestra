#include "fns/kernel/event.h"

#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fns::kernel {

SubscriptionId EventBus::subscribe(std::string topic, EventHandler handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    // next_id_ 从 1 起递增，0 保留为无效 ID。
    const SubscriptionId id = next_id_++;
    entries_.push_back(Entry{id, std::move(topic), std::move(handler)});
    return id;
}

bool EventBus::unsubscribe(SubscriptionId id) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->id == id) {
            entries_.erase(it);
            return true;
        }
    }
    return false;
}

void EventBus::publish(std::string_view topic, std::string_view payload) const {
    // 先在锁内复制处理器列表，解锁后再调用：回调中退订不会破坏遍历。
    std::vector<EventHandler> handlers;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& entry : entries_) {
            if (entry.topic == topic) {
                handlers.push_back(entry.handler);
            }
        }
    }

    for (const auto& handler : handlers) {
        try {
            handler(payload);
        } catch (...) {
            // 单个订阅者异常被吞掉，不影响其它订阅者。
        }
    }
}

std::size_t EventBus::subscriber_count(std::string_view topic) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (const auto& entry : entries_) {
        if (entry.topic == topic) {
            ++count;
        }
    }
    return count;
}

}  // namespace fns::kernel
