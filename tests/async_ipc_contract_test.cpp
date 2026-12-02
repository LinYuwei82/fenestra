// 异步 IPC 契约：默认异步、sync_ok 同步快路径、完整错误码与排队任务取消/超时。
#include <atomic>
#include <chrono>
#include <cstdio>
#include <optional>
#include <stdexcept>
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
using fns::test::FakeWebView;
using fns::test::frame_with;
using fns::test::OutcomeLog;

void test_defaults_are_async() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::ExecOn;

    // 异步是默认调度；sync_ok 关闭，需开发者显式开启同步快路径。
    CommandDescriptor descriptor;
    CHECK(descriptor.exec_on == ExecOn::Worker);
    CHECK(!descriptor.sync_ok);
}

// 异步工作线程失败时，sink 载荷应保留处理器返回的完整错误码。
void test_worker_error_code_mapping() {
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandState;
    using fns::kernel::Status;

    CommandExecutor executor(1);
    OutcomeLog log;
    const auto sink = [&](std::uint32_t, CommandState state, std::string_view payload) {
        log.push(state, std::string(payload));
    };

    executor.submit(
        41, "err.invalid",
        []() -> fns::kernel::Result<std::string> {
            return std::unexpected(Status::InvalidArgument);
        },
        1000, false, sink);
    CHECK(log.wait_for(1, 2000ms));
    auto outcome = log.take();
    CHECK(outcome.size() == 1);
    CHECK(!outcome.empty() && outcome[0].first == CommandState::Failed);
    CHECK(!outcome.empty() && outcome[0].second == "{\"code\":\"invalid_argument\"}");

    executor.submit(
        42, "err.unsupported",
        []() -> fns::kernel::Result<std::string> {
            return std::unexpected(Status::NotSupported);
        },
        1000, false, sink);
    CHECK(log.wait_for(1, 2000ms));
    outcome = log.take();
    CHECK(!outcome.empty() && outcome[0].second == "{\"code\":\"not_supported\"}");

    executor.submit(
        43, "err.throw",
        []() -> fns::kernel::Result<std::string> { throw std::runtime_error("boom"); }, 1000,
        false, sink);
    CHECK(log.wait_for(1, 2000ms));
    outcome = log.take();
    CHECK(!outcome.empty() && outcome[0].second == "{\"code\":\"failed\"}");
    executor.stop();
}

// 异步与同步路径的 Error 帧都应携带完整错误码，而不是统一 failed。
void test_bridge_error_codes() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::ExecOn;
    using fns::kernel::Status;
    using fns::kernel::make_kernel_ipc_bridge;

    CommandRegistry commands;
    const auto failing = [](Status status) {
        return [status](std::string_view) -> fns::kernel::Result<std::string> {
            return std::unexpected(status);
        };
    };
    CHECK(commands.add(CommandDescriptor{.name = "async.invalid",
                                         .capability = "",
                                         .exec_on = ExecOn::Worker,
                                         .timeout_ms = 1000,
                                         .handler = failing(Status::InvalidArgument)}));
    CHECK(commands.add(CommandDescriptor{.name = "async.unsupported",
                                         .capability = "",
                                         .exec_on = ExecOn::Worker,
                                         .timeout_ms = 1000,
                                         .handler = failing(Status::NotSupported)}));
    CHECK(commands.add(
        CommandDescriptor{.name = "async.throw",
                          .capability = "",
                          .exec_on = ExecOn::Worker,
                          .timeout_ms = 1000,
                          .handler = [](std::string_view)
                              -> fns::kernel::Result<std::string> {
                              throw std::runtime_error("boom");
                          }}));
    CHECK(commands.add(CommandDescriptor{.name = "sync.invalid",
                                         .capability = "",
                                         .exec_on = ExecOn::Main,
                                         .timeout_ms = 1000,
                                         .handler = failing(Status::InvalidArgument)}));

    FakeWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    CommandExecutor executor(2);
    const auto bridge = make_kernel_ipc_bridge(commands, security, events, webview, &executor, {});

    webview.fire_message(fns::test::invoke_text(51, "async.invalid", ""));
    webview.fire_message(fns::test::invoke_text(52, "async.unsupported", ""));
    webview.fire_message(fns::test::invoke_text(53, "async.throw", ""));
    webview.fire_message(fns::test::invoke_text(54, "sync.invalid", ""));
    CHECK(webview.wait_frames(4, 2000ms));

    for (const auto& [id, code] :
         std::vector<std::pair<std::uint32_t, std::string>>{{51, "{\"code\":\"invalid_argument\"}"},
                                                            {52, "{\"code\":\"not_supported\"}"},
                                                            {53, "{\"code\":\"failed\"}"},
                                                            {54, "{\"code\":\"invalid_argument\"}"}}) {
        const auto frame = frame_with(webview, id);
        CHECK(frame && frame->type == fns::ipc::FrameType::Error);
        CHECK(frame && frame->payload == code);
    }
    executor.stop();
}

// sync_ok 命令在调用线程内联执行；未标记的命令仍走线程池。
void test_sync_ok_inline() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::ExecOn;
    using fns::kernel::make_kernel_ipc_bridge;

    const std::thread::id caller = std::this_thread::get_id();
    std::atomic<std::thread::id> fast_thread{};
    std::atomic<std::thread::id> slow_thread{};

    CommandRegistry commands;
    CHECK(commands.add(CommandDescriptor{
        .name = "fast.size",
        .capability = "",
        .exec_on = ExecOn::Worker,
        .timeout_ms = 1000,
        .sync_ok = true,
        .handler = [&fast_thread](std::string_view) -> fns::kernel::Result<std::string> {
            fast_thread = std::this_thread::get_id();
            return std::string("42");
        }}));
    CHECK(commands.add(CommandDescriptor{
        .name = "slow.size",
        .capability = "",
        .exec_on = ExecOn::Worker,
        .timeout_ms = 1000,
        .handler = [&slow_thread](std::string_view) -> fns::kernel::Result<std::string> {
            slow_thread = std::this_thread::get_id();
            return std::string("7");
        }}));

    FakeWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    CommandExecutor executor(1);
    const auto bridge = make_kernel_ipc_bridge(commands, security, events, webview, &executor, {});

    webview.fire_message(fns::test::invoke_text(61, "fast.size", ""));
    CHECK(webview.frames().size() == 1);
    CHECK(fast_thread.load() == caller);
    const auto fast = fns::test::decode_text(webview.frames()[0]);
    CHECK(fast && fast->payload == "42");

    webview.fire_message(fns::test::invoke_text(62, "slow.size", ""));
    CHECK(webview.wait_frames(2, 2000ms));
    CHECK(slow_thread.load() != caller);
    CHECK(slow_thread.load() != std::thread::id{});
    executor.stop();
}

// 排队中的同名串行任务被取消后不得再执行。
void test_cancel_queued_serial() {
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandState;

    CommandExecutor executor(1);
    std::atomic<bool> first_started{false};
    std::atomic<bool> second_ran{false};
    OutcomeLog log;
    const auto sink = [&](std::uint32_t, CommandState state, std::string_view payload) {
        log.push(state, std::string(payload));
    };

    executor.submit(
        71, "serial.file",
        [&]() -> fns::kernel::Result<std::string> {
            first_started = true;
            std::this_thread::sleep_for(120ms);
            return std::string("first");
        },
        5000, true, sink);
    executor.submit(
        72, "serial.file",
        [&]() -> fns::kernel::Result<std::string> {
            second_ran = true;
            return std::string("second");
        },
        5000, true, sink);

    CHECK(executor.cancel(72));
    CHECK(log.wait_for(2, 3000ms));
    const auto outcomes = log.take();
    CHECK(outcomes.size() == 2);
    CHECK(!outcomes.empty() && outcomes[0].first == CommandState::Cancelled);
    CHECK(outcomes.size() == 2 && outcomes[1].first == CommandState::Responded);
    CHECK(!second_ran.load());
    executor.stop();
}

// 排队中的串行任务同样受超时约束，队首占用许可不影响后续任务到点超时。
void test_timeout_queued_serial() {
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandState;

    CommandExecutor executor(1);
    OutcomeLog log;
    const auto sink = [&](std::uint32_t, CommandState state, std::string_view payload) {
        log.push(state, std::string(payload));
    };

    executor.submit(
        81, "serial.slow",
        []() -> fns::kernel::Result<std::string> {
            std::this_thread::sleep_for(250ms);
            return std::string("first");
        },
        5000, true, sink);
    executor.submit(
        82, "serial.slow",
        []() -> fns::kernel::Result<std::string> { return std::string("second"); }, 30, true,
        sink);

    CHECK(log.wait_for(2, 3000ms));
    const auto outcomes = log.take();
    CHECK(outcomes.size() == 2);
    CHECK(!outcomes.empty() && outcomes[0].first == CommandState::TimedOut);
    CHECK(outcomes.size() == 2 && outcomes[1].first == CommandState::Responded);
    executor.stop();
}

}  // namespace

int main() {
    test_defaults_are_async();
    test_worker_error_code_mapping();
    test_bridge_error_codes();
    test_sync_ok_inline();
    test_cancel_queued_serial();
    test_timeout_queued_serial();

    if (g_failures == 0) {
        std::printf("async_ipc_contract_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "async_ipc_contract_test: %d failure(s)\n", g_failures);
    return 1;
}
