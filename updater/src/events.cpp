#include <algorithm>
#include <utility>

#include "fns/updater/events.h"

namespace fns::updater {

UpdateEventBus::Subscription::~Subscription() { unsubscribe(); }

bool UpdateEventBus::Subscription::unsubscribe() {
    return bus_ != nullptr && bus_->remove(id_);
}

std::shared_ptr<UpdateEventBus::Subscription> UpdateEventBus::subscribe(Handler handler) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::uint64_t id = next_id_++;
    handlers_.emplace_back(id, std::move(handler));
    return std::make_shared<Subscription>(this, id);
}

bool UpdateEventBus::remove(std::uint64_t id) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto found = std::find_if(handlers_.begin(), handlers_.end(),
                                    [id](const auto& entry) { return entry.first == id; });
    if (found == handlers_.end()) {
        return false;
    }
    handlers_.erase(found);
    return true;
}

void UpdateEventBus::emit(const UpdateEvent& event) {
    // 先在锁内拷出回调快照，再在锁外逐个调用：处理函数里退订或订阅都是合法动作，
    // 持锁回调会让这类宿主直接自锁。快照意味着「emit 开始时的订阅集」收到本次事件，
    // emit 期间新增的订阅从下一次事件起生效。
    std::vector<Handler> snapshot;
    {
        std::lock_guard<std::mutex> lock(mu_);
        snapshot.reserve(handlers_.size());
        for (const auto& entry : handlers_) {
            snapshot.push_back(entry.second);
        }
    }
    for (const auto& handler : snapshot) {
        handler(event);
    }
}

std::size_t UpdateEventBus::subscriber_count() const {
    std::lock_guard<std::mutex> lock(mu_);
    return handlers_.size();
}

}  // namespace fns::updater
