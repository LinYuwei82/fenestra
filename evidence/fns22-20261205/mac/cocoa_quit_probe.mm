// #22 观察项探针（一次性，不入库）：cocoa 非主线程 quit / 装配期 quit 行为。
// 形态对齐 win32_quit_threading_test；每进程一场景，挂死由外部看门狗判。
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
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

// 场景 actor：主窗在场，actor 线程延迟 quit → run() 必须返回且不销毁窗。
void check_actor_thread_quit_exits() {
    auto platform = fns::kernel::make_cocoa_platform();
    auto result = platform->create_window(make_options("fns22_cocoa_actor"));
    if (!result.has_value()) {
        std::fprintf(stderr, "FAIL create_window\n");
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
    CHECK(window->is_open());
}

// 场景 pre-main：装配期主线程 quit → run 是否直返（cocoa 无置旗机制）。
void check_pre_run_quit_returns_immediately() {
    auto platform = fns::kernel::make_cocoa_platform();
    platform->quit();

    const auto start = std::chrono::steady_clock::now();
    const int exit_code = platform->run();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
            .count();
    std::fprintf(stderr, "pre-main: run elapsed=%lldms exit=%d\n", (long long)elapsed, exit_code);
    CHECK(exit_code == 0);
    CHECK(elapsed < 5000);
}

// 场景 pre-actor：装配期 actor 线程 quit（join 保证先于 run）→ run 是否直返。
void check_pre_run_actor_quit_returns_immediately() {
    auto platform = fns::kernel::make_cocoa_platform();
    fns::kernel::Platform* raw_platform = platform.get();
    std::thread actor([raw_platform] { raw_platform->quit(); });
    actor.join();

    const auto start = std::chrono::steady_clock::now();
    const int exit_code = platform->run();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
            .count();
    std::fprintf(stderr, "pre-actor: run elapsed=%lldms exit=%d\n", (long long)elapsed, exit_code);
    CHECK(exit_code == 0);
    CHECK(elapsed < 5000);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "actor") {
        check_actor_thread_quit_exits();
    } else if (mode == "pre-main") {
        check_pre_run_quit_returns_immediately();
    } else if (mode == "pre-actor") {
        check_pre_run_actor_quit_returns_immediately();
    } else {
        std::fprintf(stderr, "usage: cocoa_quit_probe actor|pre-main|pre-actor\n");
        return 2;
    }
    if (g_failures != 0) {
        std::fprintf(stderr, "cocoa_quit_probe[%s]: %d failures\n", mode.c_str(), g_failures);
        return 1;
    }
    std::fprintf(stderr, "cocoa_quit_probe[%s]: ok\n", mode.c_str());
    return 0;
}
