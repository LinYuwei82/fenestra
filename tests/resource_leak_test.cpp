// 资源回收回归测试：
//   1) IPC 请求表：大量 invoke + 超时 + 取消后必须回到 0；
//   2) 同名串行队列：等待期间被取消/超时的任务不得卡住后续任务；
//   3) Windows：窗口与菜单栏反复创建销毁，内核句柄与 GDI/USER 对象不增长。
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#endif

#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
#include "fns/kernel/menu.h"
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

using namespace std::chrono_literals;
using fns::kernel::CommandDescriptor;
using fns::kernel::CommandExecutor;
using fns::kernel::CommandRegistry;
using fns::kernel::ExecOn;

// 轮询直到请求表清空；返回是否在期限内清空。
bool wait_drained(const CommandExecutor& executor, std::size_t expected,
                  std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (executor.pending_count() == expected) {
            return true;
        }
        std::this_thread::sleep_for(5ms);
    }
    return executor.pending_count() == expected;
}

void test_request_table_recycling() {
    CommandExecutor executor(4);
    std::atomic<int> delivered{0};

    // 混合三种生命周期：正常返回、超时、主动取消；全部终态后请求表必须清空。
    for (std::uint32_t i = 0; i < 200; ++i) {
        const std::uint32_t base = i * 3 + 1;
        executor.submit(
            base, "leak.echo",
            [](std::stop_token) -> fns::kernel::Result<std::string> { return std::string("ok"); }, 2000, false,
            [&delivered](std::uint32_t, fns::kernel::CommandState, std::string_view) {
                delivered.fetch_add(1);
            });
        executor.submit(
            base + 1, "leak.slow",
            [](std::stop_token) -> fns::kernel::Result<std::string> {
                std::this_thread::sleep_for(5ms);
                return std::string("late");
            },
            1, false,
            [&delivered](std::uint32_t, fns::kernel::CommandState, std::string_view) {
                delivered.fetch_add(1);
            });
        executor.submit(
            base + 2, "leak.cancel",
            [](std::stop_token) -> fns::kernel::Result<std::string> {
                std::this_thread::sleep_for(50ms);
                return std::string("late");
            },
            5000, false,
            [&delivered](std::uint32_t, fns::kernel::CommandState, std::string_view) {
                delivered.fetch_add(1);
            });
        (void)executor.cancel(base + 2);
    }

    CHECK(wait_drained(executor, 0, 5000ms));
    CHECK(executor.pending_count() == 0);
    // 取消与超时的任务各回报一次，晚到结果不得二次回调。
    CHECK(delivered.load() == 600);
    executor.stop();
}

void test_serial_lane_recycling() {
    CommandExecutor executor(2);
    std::atomic<int> delivered{0};

    // 队首长期占用串行许可，后续同名任务在等待中全部超时。
    std::atomic<bool> head_started{false};
    executor.submit(
        1, "lane.job",
        [&head_started](std::stop_token) -> fns::kernel::Result<std::string> {
            head_started = true;
            std::this_thread::sleep_for(300ms);
            return std::string("head");
        },
        0, true,
        [&delivered](std::uint32_t, fns::kernel::CommandState, std::string_view) {
            delivered.fetch_add(1);
        });
    for (int i = 0; i < 100 && !head_started.load(); ++i) {
        std::this_thread::sleep_for(2ms);
    }
    CHECK(head_started.load());

    for (std::uint32_t i = 0; i < 30; ++i) {
        executor.submit(
            100 + i, "lane.job",
            [](std::stop_token) -> fns::kernel::Result<std::string> { return std::string("queued"); }, 2, true,
            [&delivered](std::uint32_t, fns::kernel::CommandState, std::string_view) {
                delivered.fetch_add(1);
            });
    }
    // 等待中的任务超时后应从请求表移除，只剩队首仍在运行。
    CHECK(wait_drained(executor, 1, 2000ms));
    CHECK(executor.pending_count() == 1);

    // 取消队首后，同名串行队列必须能重新接受并执行新任务。
    CHECK(executor.cancel(1));
    CHECK(wait_drained(executor, 0, 2000ms));
    std::atomic<bool> ran{false};
    executor.submit(
        9999, "lane.job",
        [&ran](std::stop_token) -> fns::kernel::Result<std::string> {
            ran = true;
            return std::string("done");
        },
        0, true, [](std::uint32_t, fns::kernel::CommandState, std::string_view) {});
    for (int i = 0; i < 200 && !ran.load(); ++i) {
        std::this_thread::sleep_for(5ms);
    }
    CHECK(ran.load());
    executor.stop();
}

#if defined(_WIN32)

struct ProcSample {
    DWORD handles = 0;
    DWORD gdi = 0;
    DWORD user = 0;
};

ProcSample sample_process() {
    ProcSample s;
    (void)GetProcessHandleCount(GetCurrentProcess(), &s.handles);
    s.gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    s.user = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    return s;
}

fns::kernel::Menu probe_menu() {
    fns::kernel::MenuItem item;
    item.kind = fns::kernel::MenuItemKind::Command;
    item.id = "probe.command";
    item.label = "Probe";
    return fns::kernel::Menu{item};
}

void test_window_and_menu_lifecycle() {
    const ProcSample base = sample_process();
    {
        auto platform = fns::kernel::make_win32_platform();
        CHECK(platform != nullptr);

        fns::kernel::WindowOptions options;
        options.title = "resource leak";
        options.width = 320;
        options.height = 200;

        // 先热身一轮，消除首次创建窗口类的微量一次性分配。
        {
            auto warmup = platform->create_window(options);
            CHECK(warmup.has_value());
            warmup->reset();
        }
        const ProcSample warm = sample_process();

        for (int i = 0; i < 150; ++i) {
            auto created = platform->create_window(options);
            CHECK(created.has_value());
            if (!created.has_value()) {
                break;
            }
            if (i % 10 == 0) {
                CHECK(platform->set_menu_bar(**created, probe_menu(), [](std::string_view) {}));
            }
            created->reset();
        }

        const ProcSample after = sample_process();
        // 句柄/GDI/USER 允许极小波动，但不得随迭代线性增长。
        CHECK(after.handles <= warm.handles + 8);
        CHECK(after.gdi <= warm.gdi + 4);
        CHECK(after.user <= warm.user + 8);
    }
    // 平台析构后菜单与消息窗口必须释放，USER/GDI 回落到基线附近。
    const ProcSample released = sample_process();
    CHECK(released.user <= base.user + 4);
    CHECK(released.gdi <= base.gdi + 4);
}

#endif

}  // namespace

int main() {
    test_request_table_recycling();
    test_serial_lane_recycling();
#if defined(_WIN32)
    test_window_and_menu_lifecycle();
#endif

    if (g_failures == 0) {
        std::printf("resource_leak_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "resource_leak_test: %d failure(s)\n", g_failures);
    return 1;
}
