// 异步 IPC：固定线程池、同名串行、取消/超时状态机与桥接层回包。
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "async_ipc_test_util.h"
#include "fns/ipc/frame.h"
#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/security.h"
#include "fns/kernel/webview.h"
#include "frame_test_util.h"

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
using fns::test::count_frames_with;
using fns::test::dump_frames;
using fns::test::FakeWebView;
using fns::test::OutcomeLog;
using fns::test::ReleaseGate;
using fns::test::wait_frame_with;

void test_worker_thread_and_timeout() {
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandState;

    CommandExecutor executor(2);
    CHECK(executor.worker_count() == 2);

    const std::thread::id caller = std::this_thread::get_id();
    std::atomic<bool> off_caller{false};
    OutcomeLog log;
    executor.submit(
        1, "work.thread",
        [&](std::stop_token) -> fns::kernel::Result<std::string> {
            off_caller = std::this_thread::get_id() != caller;
            return std::string("ok");
        },
        1000, false,
        [&](std::uint32_t, CommandState state, std::string_view payload) {
            log.push(state, std::string(payload));
        });
    CHECK(log.wait_for(1, 2000ms));
    const auto first = log.take();
    CHECK(first.size() == 1);
    CHECK(!first.empty() && first[0].first == CommandState::Responded);
    CHECK(!first.empty() && first[0].second == "ok");
    CHECK(off_caller.load());

    // 超时后任务被标记 TimedOut，晚到的结果不得再次回调。
    // 处理器被门挡在超时点之后：先后由测设决定，不再取决于 timer 线程的调度运气。
    OutcomeLog timeout_log;
    ReleaseGate slow_gate;
    executor.submit(
        2, "work.slow",
        [&slow_gate](std::stop_token) -> fns::kernel::Result<std::string> {
            slow_gate.wait();
            return std::string("late");
        },
        100, false,
        [&](std::uint32_t, CommandState state, std::string_view payload) {
            timeout_log.push(state, std::string(payload));
        });
    CHECK(timeout_log.wait_for(1, 2000ms));
    const auto timed = timeout_log.take();
    CHECK(timed.size() == 1);
    CHECK(!timed.empty() && timed[0].first == CommandState::TimedOut);

    // 放行后处理器返回的成功结果不得再次回调。
    slow_gate.open();
    std::this_thread::sleep_for(200ms);
    CHECK(timeout_log.take().empty());

    executor.stop();
}

void test_serial_by_name() {
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandState;

    CommandExecutor executor(4);
    std::atomic<int> running{0};
    std::atomic<int> max_running{0};
    std::atomic<int> completed{0};
    OutcomeLog log;

    for (std::uint32_t i = 1; i <= 4; ++i) {
        executor.submit(
            i, "serial.write",
            [&](std::stop_token) -> fns::kernel::Result<std::string> {
                const int now = ++running;
                int seen = max_running.load();
                while (now > seen && !max_running.compare_exchange_weak(seen, now)) {
                }
                std::this_thread::sleep_for(15ms);
                --running;
                return std::string("done");
            },
            5000, true,
            [&](std::uint32_t, CommandState state, std::string_view payload) {
                ++completed;
                log.push(state, std::string(payload));
            });
    }
    CHECK(log.wait_for(4, 3000ms));
    CHECK(completed.load() == 4);
    CHECK(max_running.load() == 1);
    executor.stop();
}

void test_cancel_running() {
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandState;

    CommandExecutor executor(2);
    std::atomic<bool> started{false};
    OutcomeLog log;
    // 处理器停在门后：取消一定落在「运行中」窗口内，不再与处理器自身的睡眠赛跑。
    ReleaseGate cancel_gate;
    executor.submit(
        7, "work.cancel",
        [&](std::stop_token) -> fns::kernel::Result<std::string> {
            started = true;
            cancel_gate.wait();
            return std::string("late");
        },
        5000, false,
        [&](std::uint32_t, CommandState state, std::string_view payload) {
            log.push(state, std::string(payload));
        });

    for (int i = 0; i < 100 && !started.load(); ++i) {
        std::this_thread::sleep_for(2ms);
    }
    CHECK(started.load());
    CHECK(executor.state(7) == CommandState::Running);
    CHECK(executor.cancel(7));
    CHECK(!executor.cancel(7));
    CHECK(log.wait_for(1, 1000ms));
    const auto outcomes = log.take();
    CHECK(outcomes.size() == 1);
    CHECK(!outcomes.empty() && outcomes[0].first == CommandState::Cancelled);

    // 放行后处理器返回的成功结果不得再次回调。
    cancel_gate.open();
    std::this_thread::sleep_for(200ms);
    CHECK(log.take().empty());
    executor.stop();
}

void test_bridge_async_worker() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::ExecOn;
    using fns::kernel::make_kernel_ipc_bridge;

    // 处理器被门挡在超时之后：超时帧与迟到结果的先后由测设决定，而非 timer 线程的调度运气。
    ReleaseGate timeout_gate;
    CommandRegistry commands;
    CHECK(commands.add(CommandDescriptor{
        .name = "work.echo",
        .capability = "",
        .exec_on = ExecOn::Worker,
        .timeout_ms = 1000,
        .one_way = false,
        .serial = false,
        .handler = [](std::string_view payload) -> fns::kernel::Result<std::string> {
            const auto source = fns::kernel::current_command_window_index();
            CHECK(source.has_value() && *source == 4);
            return std::string(payload);
        }}));
    CHECK(commands.add(
        CommandDescriptor{.name = "work.timeout",
                          .capability = "",
                          .exec_on = ExecOn::Worker,
                          .timeout_ms = 100,
                          .one_way = false,
                          .serial = false,
                          .handler = [&timeout_gate](
                                         std::string_view) -> fns::kernel::Result<std::string> {
                              timeout_gate.wait();
                              return std::string("late");
                          }}));

    FakeWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    CommandExecutor executor(2);
    const auto bridge =
        make_kernel_ipc_bridge(commands, security, events, webview, &executor, {}, 4);

    webview.fire_message(fns::test::invoke_text(11, "work.echo", "hello"));
    CHECK(webview.wait_frames(1, 2000ms));
    const auto echoed = fns::test::decode_text(webview.frames()[0]);
    CHECK(echoed && echoed->type == fns::ipc::FrameType::Response);
    CHECK(echoed && echoed->id == 11);
    CHECK(echoed && echoed->payload == "hello");

    webview.fire_message(fns::test::invoke_text(12, "work.timeout", ""));
    const auto timed = wait_frame_with(webview, 12, 2000ms);
    const bool timed_ok = timed && timed->type == fns::ipc::FrameType::Error &&
                          timed->payload == "{\"code\":\"timed_out\"}";
    if (!timed_ok) {
        dump_frames(webview, "async_ipc:work.timeout");
    }
    CHECK(timed_ok);

    // 放行后处理器返回的成功结果仍被丢弃：id 12 只有超时那一帧。
    timeout_gate.open();
    std::this_thread::sleep_for(200ms);
    if (count_frames_with(webview, 12) != 1) {
        dump_frames(webview, "async_ipc:work.timeout:late");
    }
    CHECK(count_frames_with(webview, 12) == 1);

    executor.stop();
}

void test_bridge_cancel_frame() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::ExecOn;
    using fns::kernel::make_kernel_ipc_bridge;

    std::atomic<bool> started{false};
    CommandRegistry commands;
    CHECK(commands.add(CommandDescriptor{
        .name = "work.cancel",
        .capability = "",
        .exec_on = ExecOn::Worker,
        .timeout_ms = 5000,
        .one_way = false,
        .serial = false,
        .handler = [&started](std::string_view) -> fns::kernel::Result<std::string> {
            started = true;
            std::this_thread::sleep_for(100ms);
            return std::string("late");
        }}));

    FakeWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    CommandExecutor executor(2);
    const auto bridge = make_kernel_ipc_bridge(commands, security, events, webview, &executor, {});

    webview.fire_message(fns::test::invoke_text(21, "work.cancel", ""));
    for (int i = 0; i < 200 && !started.load(); ++i) {
        std::this_thread::sleep_for(2ms);
    }
    CHECK(started.load());

    webview.fire_message(fns::test::encode_text(fns::ipc::FrameType::Cancel, 21, "", ""));
    CHECK(webview.wait_frames(1, 2000ms));
    const auto cancelled = fns::test::decode_text(webview.frames()[0]);
    CHECK(cancelled && cancelled->type == fns::ipc::FrameType::Error);
    CHECK(cancelled && cancelled->id == 21);
    CHECK(cancelled && cancelled->payload == "{\"code\":\"cancelled\"}");

    // 晚到的结果不会产生第二帧。
    std::this_thread::sleep_for(200ms);
    CHECK(webview.frames().size() == 1);
    executor.stop();
}

}  // namespace

int main() {
    test_worker_thread_and_timeout();
    test_serial_by_name();
    test_cancel_running();
    test_bridge_async_worker();
    test_bridge_cancel_frame();

    if (g_failures == 0) {
        std::printf("async_ipc_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "async_ipc_test: %d failure(s)\n", g_failures);
    return 1;
}
