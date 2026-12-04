// quit 线程限定（狗粮 #22，mac 固化档）：run 已起时 actor 线程直调 quit() 必须
// 让 run() 返回且不销毁窗（[NSApp stop:]＋postEvent 跨线程实测受得住，无需转发
// 层，见 docs/window-lifetime-quit.md §7）；装配期（run 未起）quit——主线程或
// actor 线程——置旗，run() 入口直返（旧形态 stop: 无持久状态＝run 永挂，探针
// 挂死实档＝本用例两 pre-run 场景对旧码必红，hang 由 CTest TIMEOUT 判红）。
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>

#include "fns/kernel/platform.h"
#include "fns/kernel/window.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

constexpr auto kLateQuitDelay = std::chrono::milliseconds(500);

fns::kernel::WindowOptions make_options(const char* title) {
    fns::kernel::WindowOptions options;
    options.title = title;
    options.width = 320;
    options.height = 200;
    return options;
}

// 场景 1：主窗在场，actor 线程延迟直调 quit() → run() 返回且不销毁窗。
void check_actor_thread_quit_exits() {
    auto platform = fns::kernel::make_cocoa_platform();
    auto result = platform->create_window(make_options("fns22_cocoa_actor"));
    if (!result.has_value()) {
        std::fprintf(stderr, "FAIL create_window(fns22_cocoa_actor)\n");
        ++g_failures;
        return;
    }
    auto window = std::move(*result);
    window->show();
    fns::kernel::Platform* raw_platform = platform.get();

    std::thread actor([raw_platform] {
        std::this_thread::sleep_for(kLateQuitDelay);
        raw_platform->quit();
    });

    const int exit_code = platform->run();
    actor.join();
    CHECK(exit_code == 0);
    CHECK(window->is_open());  // quit 只退循环，不销毁窗（#21 销毁语义独立）
}

// 场景 2：装配期主线程 quit → run() 入口直返，不进 NSApp run。
void check_pre_run_quit_returns_immediately() {
    auto platform = fns::kernel::make_cocoa_platform();
    platform->quit();

    const auto start = std::chrono::steady_clock::now();
    const int exit_code = platform->run();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start)
            .count();
    CHECK(exit_code == 0);
    CHECK(elapsed < 5);
}

// 场景 3：装配期由 actor 线程置旗（run 尚未起）→ 随后 run() 仍须直返。
void check_pre_run_actor_quit_returns_immediately() {
    auto platform = fns::kernel::make_cocoa_platform();
    fns::kernel::Platform* raw_platform = platform.get();
    std::thread actor([raw_platform] { raw_platform->quit(); });
    actor.join();  // 保证置旗发生在 run 之前

    const auto start = std::chrono::steady_clock::now();
    const int exit_code = platform->run();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start)
            .count();
    CHECK(exit_code == 0);
    CHECK(elapsed < 5);
}

}  // namespace

int main() {
    check_actor_thread_quit_exits();
    check_pre_run_quit_returns_immediately();
    check_pre_run_actor_quit_returns_immediately();
    if (g_failures != 0) {
        std::fprintf(stderr, "cocoa_quit_threading: %d failures\n", g_failures);
        return 1;
    }
    std::fprintf(stderr, "cocoa_quit_threading: ok\n");
    return 0;
}
