// 异步 IPC：固定线程池、同名串行、取消/超时状态机与桥接层回包。
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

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

// 记录回调的接收器：线程安全，可在等待后一次性取走结果。
class OutcomeLog {
   public:
    bool wait_for(std::size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return outcomes_.size() >= count; });
    }

    std::vector<std::pair<fns::kernel::CommandState, std::string>> take() {
        std::lock_guard lock(mutex_);
        return std::move(outcomes_);
    }

    void push(fns::kernel::CommandState state, std::string payload) {
        {
            std::lock_guard lock(mutex_);
            outcomes_.emplace_back(state, std::move(payload));
        }
        cv_.notify_all();
    }

   private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::pair<fns::kernel::CommandState, std::string>> outcomes_;
};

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
        [&]() -> fns::kernel::Result<std::string> {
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
    OutcomeLog timeout_log;
    executor.submit(
        2, "work.slow",
        []() -> fns::kernel::Result<std::string> {
            std::this_thread::sleep_for(120ms);
            return std::string("late");
        },
        20, false,
        [&](std::uint32_t, CommandState state, std::string_view payload) {
            timeout_log.push(state, std::string(payload));
        });
    CHECK(timeout_log.wait_for(1, 1000ms));
    std::this_thread::sleep_for(250ms);
    const auto timed = timeout_log.take();
    CHECK(timed.size() == 1);
    CHECK(!timed.empty() && timed[0].first == CommandState::TimedOut);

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
            [&]() -> fns::kernel::Result<std::string> {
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
    executor.submit(
        7, "work.cancel",
        [&]() -> fns::kernel::Result<std::string> {
            started = true;
            std::this_thread::sleep_for(100ms);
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
    std::this_thread::sleep_for(200ms);
    const auto outcomes = log.take();
    CHECK(outcomes.size() == 1);
    CHECK(!outcomes.empty() && outcomes[0].first == CommandState::Cancelled);
    executor.stop();
}

// 假 WebView：记录下行帧文本；异步回包来自工作线程，需加锁。
class FakeWebView final : public fns::kernel::WebView {
   public:
    bool load_url(std::string_view) override { return true; }
    bool load_html(std::string_view) override { return true; }
    void eval(std::string_view) override {}
    void resize(int, int) override {}
    void on_navigation_completed(fns::kernel::NavigationCallback) override {}
    void on_message(fns::kernel::MessageCallback callback) override {
        message_cb_ = std::move(callback);
    }
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    void post_text(std::string_view text) override {
        {
            std::lock_guard lock(mutex_);
            frames_.emplace_back(text);
        }
        cv_.notify_all();
    }

    void fire_message(std::string_view raw) {
        if (message_cb_) {
            message_cb_(raw);
        }
    }

    bool wait_frames(std::size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return frames_.size() >= count; });
    }

    std::vector<std::string> frames() {
        std::lock_guard lock(mutex_);
        return frames_;
    }

   private:
    fns::kernel::MessageCallback message_cb_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::string> frames_;
};

void test_bridge_async_worker() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::ExecOn;
    using fns::kernel::make_kernel_ipc_bridge;

    CommandRegistry commands;
    CHECK(commands.add(CommandDescriptor{
        .name = "work.echo",
        .capability = "",
        .exec_on = ExecOn::Worker,
        .timeout_ms = 1000,
        .one_way = false,
        .serial = false,
        .handler = [](std::string_view payload) -> fns::kernel::Result<std::string> {
            return std::string(payload);
        }}));
    CHECK(commands.add(
        CommandDescriptor{.name = "work.timeout",
                          .capability = "",
                          .exec_on = ExecOn::Worker,
                          .timeout_ms = 30,
                          .one_way = false,
                          .serial = false,
                          .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
                              std::this_thread::sleep_for(120ms);
                              return std::string("late");
                          }}));

    FakeWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    CommandExecutor executor(2);
    const auto bridge = make_kernel_ipc_bridge(commands, security, events, webview, &executor, {});

    webview.fire_message(fns::test::invoke_text(11, "work.echo", "hello"));
    CHECK(webview.wait_frames(1, 2000ms));
    const auto echoed = fns::test::decode_text(webview.frames()[0]);
    CHECK(echoed && echoed->type == fns::ipc::FrameType::Response);
    CHECK(echoed && echoed->id == 11);
    CHECK(echoed && echoed->payload == "hello");

    webview.fire_message(fns::test::invoke_text(12, "work.timeout", ""));
    CHECK(webview.wait_frames(2, 2000ms));
    const auto timed = fns::test::decode_text(webview.frames()[1]);
    CHECK(timed && timed->type == fns::ipc::FrameType::Error);
    CHECK(timed && timed->id == 12);
    CHECK(timed && timed->payload == "timed_out");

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
    CHECK(cancelled && cancelled->payload == "cancelled");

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
