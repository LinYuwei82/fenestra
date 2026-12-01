// 单实例守卫：首个实例为主，后续实例为从，释放后可重新成为主实例。
#include <chrono>
#include <cstdio>
#include <string>

#include "fns/kernel/single_instance.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

}  // namespace

int main() {
    using fns::kernel::InstanceState;
    using fns::kernel::SingleInstance;

    // 每次运行使用唯一 id，避免与并行测试或其他进程冲突。
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string app_id = "fns-single-instance-" + std::to_string(stamp);

    {
        SingleInstance first(app_id);
        CHECK(first.acquire() == InstanceState::Primary);
        CHECK(first.is_primary());
        // 重复 acquire 复用首次结果。
        CHECK(first.acquire() == InstanceState::Primary);

        SingleInstance second(app_id);
        CHECK(second.acquire() == InstanceState::Secondary);
        CHECK(!second.is_primary());
    }

    // 首个实例释放后，新的实例应能取得主导权。
    {
        SingleInstance third(app_id);
        CHECK(third.acquire() == InstanceState::Primary);
        CHECK(third.is_primary());
    }

    std::printf("single_instance_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
