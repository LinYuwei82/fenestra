// WP-5 事件流用例：订阅表语义（RAII／幂等退订／回调期改表不自锁／顺序稳定）。
// 服务侧的事件序列在 service_test 里按阶段钉。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "fns/updater/events.h"

int g_failures = 0;

#define CHECK(cond)                                                             \
    do {                                                                        \
        if (!(cond)) {                                                          \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            ++g_failures;                                                       \
        }                                                                       \
    } while (0)

namespace {

using fns::updater::UpdateEvent;
using fns::updater::UpdateEventBus;
using fns::updater::UpdateEventKind;

UpdateEvent event(UpdateEventKind kind, std::uint64_t received = 0) {
    UpdateEvent out;
    out.kind = kind;
    out.received = received;
    return out;
}

}  // namespace

int main() {
    // 基本投递：按订阅顺序，字段原样带到处理函数。
    {
        UpdateEventBus bus;
        std::vector<std::string> log;
        auto first = bus.subscribe([&log](const UpdateEvent& e) {
            log.push_back(std::string(fns::updater::to_string(e.kind)) + ":1");
        });
        auto second = bus.subscribe([&log](const UpdateEvent& e) {
            log.push_back(std::string(fns::updater::to_string(e.kind)) + ":2");
        });
        CHECK(bus.subscriber_count() == 2);
        bus.emit(event(UpdateEventKind::Checking));
        bus.emit(event(UpdateEventKind::DownloadProgress, 4096));
        const std::vector<std::string> want{"checking:1", "checking:2", "download-progress:1",
                                            "download-progress:2"};
        CHECK(log == want);

        // 显式退订后不再收；重复退订幂等且只算一次。
        CHECK(second->unsubscribe());
        CHECK(!second->unsubscribe());
        CHECK(bus.subscriber_count() == 1);
        log.clear();
        bus.emit(event(UpdateEventKind::Downloaded));
        CHECK(log == std::vector<std::string>{"downloaded:1"});
    }

    // RAII：句柄析构即退订（宿主忘调 unsubscribe 也不泄漏回调）。
    {
        UpdateEventBus bus;
        int hits = 0;
        {
            auto scoped = bus.subscribe([&hits](const UpdateEvent&) { ++hits; });
            bus.emit(event(UpdateEventKind::Checking));
            CHECK(hits == 1);
            CHECK(bus.subscriber_count() == 1);
        }
        CHECK(bus.subscriber_count() == 0);
        bus.emit(event(UpdateEventKind::Checking));
        CHECK(hits == 1);  // 反向锚：析构没退订时此处为 2
    }

    // shared_ptr 语义：多份强引用只注册一条，最后一个引用消失才摘。
    {
        UpdateEventBus bus;
        int hits = 0;
        auto handle = bus.subscribe([&hits](const UpdateEvent&) { ++hits; });
        auto alias = handle;
        CHECK(handle->id() == alias->id());
        handle.reset();
        bus.emit(event(UpdateEventKind::Checking));
        CHECK(hits == 1);  // alias 仍在，订阅不该消失
        alias.reset();
        CHECK(bus.subscriber_count() == 0);
    }

    // 回调期改表：处理函数内部退订／新增不得死锁，且不得影响本轮已快照的序列。
    {
        UpdateEventBus bus;
        std::vector<std::string> log;
        std::shared_ptr<UpdateEventBus::Subscription> late;
        std::shared_ptr<UpdateEventBus::Subscription> self;
        self = bus.subscribe([&log, &late, &bus, &self](const UpdateEvent&) {
            log.push_back("self");
            self->unsubscribe();  // 退掉自己
            late = bus.subscribe([&log](const UpdateEvent&) { log.push_back("late"); });
        });
        auto other = bus.subscribe([&log](const UpdateEvent&) { log.push_back("second"); });
        bus.emit(event(UpdateEventKind::Checking));
        const std::vector<std::string> first_round{"self", "second"};
        CHECK(log == first_round);
        CHECK(other->id() != 0);
        log.clear();
        bus.emit(event(UpdateEventKind::Checking));
        // 本轮已退订的 self 不再来；回调里新增的 late 在下一轮生效。
        const std::vector<std::string> second_round{"second", "late"};
        CHECK(log == second_round);
        late.reset();
        CHECK(bus.subscriber_count() == 1);
    }

    // 无人订阅时 emit 不炸（服务在无 UI 场景下照发事件）。
    {
        UpdateEventBus bus;
        bus.emit(event(UpdateEventKind::Error));
        CHECK(bus.subscriber_count() == 0);
    }

    std::printf("events_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
