// Main 命令 UI 线程收口契约（狗粮 #18②）：跨线程 marshaling、装配期直调、
// Worker 不受影响、UI 线程自调不死锁，以及两线程并发 about.open 复用恒一扇。
// 独立成文件（500 行闸门），配套设计稿 docs/about-window-win-dual-dpi.md。
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <functional>
#include <latch>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include "fns/kernel/runtime.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::CommandResult;
using fns::kernel::ExecOn;
using fns::kernel::Platform;
using fns::kernel::RuntimeConfig;
using fns::kernel::WindowOptions;

RuntimeConfig make_config() {
    RuntimeConfig config;
    config.window.title = "main_thread_dispatch_test";
    config.window.width = 320;
    config.window.height = 200;
    config.start_url = "about:blank";
    return config;
}

// 带真实 UI 循环线程的假平台：post 入队，run 线程排空。null 平台的 post 是
// 就地执行，无法证明 marshaling 后的串行化，因此循环线程必须独立存在。
class LoopPlatform final : public Platform {
   public:
    explicit LoopPlatform(std::unique_ptr<Platform> inner) : inner_(std::move(inner)) {}

    fns::kernel::PlatformInfo info() const override { return inner_->info(); }
    fns::kernel::Result<std::unique_ptr<fns::kernel::Window>> create_window(
        const WindowOptions& options) override {
        // 拉宽 check-then-act 竞态窗口：摘掉 marshaling 分支（变异）时两线程
        // 必然先后通过复用判断、各建一扇，契约断言确定翻红。
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        return inner_->create_window(options);
    }
    fns::kernel::Result<std::unique_ptr<fns::kernel::WebView>> create_webview(
        fns::kernel::Window& window) override {
        return inner_->create_webview(window);
    }

    int run() override {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            ui_thread_ = std::this_thread::get_id();
            loop_ready_ = true;
        }
        cv_.notify_all();
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
                if (queue_.empty()) {
                    return 0;
                }
                task = std::move(queue_.front());
                queue_.pop_front();
            }
            task();
        }
    }
    void quit() override {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        cv_.notify_all();
    }
    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            queue_.push_back(std::move(task));
        }
        cv_.notify_one();
    }
    // 与真实后端同构：run() 未启动的装配期按 UI 线程处理，保持直调语义。
    bool running_on_ui_thread() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return !loop_ready_ || std::this_thread::get_id() == ui_thread_;
    }

    void wait_loop_ready() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return loop_ready_; });
    }
    std::thread::id ui_thread() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return ui_thread_;
    }

   private:
    std::unique_ptr<Platform> inner_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    std::thread::id ui_thread_;
    bool loop_ready_ = false;
    bool stopping_ = false;
};

}  // namespace

int main() {
    using fns::kernel::make_null_platform;
    using fns::kernel::Runtime;

    auto platform = std::make_unique<LoopPlatform>(make_null_platform());
    auto* loop = platform.get();
    Runtime app(make_config(), std::move(platform));

    std::thread::id handler_thread;
    fns::kernel::Runtime* context_runtime = nullptr;
    fns::kernel::CommandDescriptor main_command;
    main_command.name = "probe.main";
    main_command.capability = "probe.main";
    main_command.exec_on = ExecOn::Main;
    main_command.handler = [&handler_thread, &context_runtime](std::string_view) -> CommandResult {
        handler_thread = std::this_thread::get_id();
        context_runtime = fns::kernel::current_command_context().runtime;
        return "ok";
    };
    (void)app.commands().add(std::move(main_command));

    fns::kernel::CommandDescriptor throw_command;
    throw_command.name = "probe.throw";
    throw_command.capability = "probe.throw";
    throw_command.exec_on = ExecOn::Main;
    throw_command.handler = [](std::string_view) -> CommandResult {
        throw std::runtime_error("boom");
    };
    (void)app.commands().add(std::move(throw_command));

    fns::kernel::CommandDescriptor worker_command;
    worker_command.name = "probe.worker";
    worker_command.capability = "probe.worker";
    worker_command.handler = [&handler_thread](std::string_view) -> CommandResult {
        handler_thread = std::this_thread::get_id();
        return "ok";
    };
    (void)app.commands().add(std::move(worker_command));

    // 1) 装配期（run 未启动）：Main 命令在调用线程直调，不 post-等待自悬挂。
    CHECK(app.initialize());
    CHECK(app.window_count() == 1);
    handler_thread = std::thread::id();
    CHECK(app.commands().invoke("probe.main", "{}").has_value());
    CHECK(handler_thread == std::this_thread::get_id());
    CHECK(context_runtime == &app);

    std::thread ui_loop([loop] { loop->run(); });
    loop->wait_loop_ready();
    const std::thread::id ui_thread = loop->ui_thread();

    // 2) 非 UI 线程调 Main：marshaling 到 UI 循环线程执行，值同步回传。
    handler_thread = std::thread::id();
    context_runtime = nullptr;
    bool marshaled_ok = false;
    {
        std::thread caller([&] {
            const auto result = app.commands().invoke("probe.main", "{}");
            marshaled_ok = result.has_value() && *result == "ok";
        });
        caller.join();
    }
    CHECK(marshaled_ok);
    CHECK(handler_thread == ui_thread);
    CHECK(context_runtime == &app);

    // 3) 处理器异常经任务内捕获，以 Failed 信封随结果传播，不击穿 UI 循环。
    {
        bool caught = false;
        std::thread caller([&] {
            const auto result = app.commands().invoke("probe.throw", "{}");
            caught = !result.has_value() && result.error().code == fns::kernel::Status::Failed &&
                     result.error().detail.find("boom") != std::string::npos;
        });
        caller.join();
        CHECK(caught);
    }

    // 4) Worker 命令不受 marshaling 影响：仍在调用线程执行。
    handler_thread = std::thread::id();
    {
        std::thread::id caller_id;
        std::thread caller([&] {
            caller_id = std::this_thread::get_id();
            (void)app.commands().invoke("probe.worker", "{}");
        });
        caller.join();
        CHECK(handler_thread == caller_id);
    }

    // 5) UI 线程自调 Main：直调返回，不得 post-等待自身而死锁。
    {
        std::atomic<bool> done{false};
        bool inline_ok = false;
        loop->post([&] {
            handler_thread = std::thread::id();
            const auto result = app.commands().invoke("probe.main", "{}");
            inline_ok = result.has_value() && handler_thread == std::this_thread::get_id();
            done.store(true);
        });
        while (!done.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(inline_ok);
    }

    // 6) 并发 about.open 契约（#18② 本体）：两线程同刻打开关于页，复用判断
    //    经 UI 线程串行化后必须恒一扇；串行第三次仍复用。
    {
        std::latch gate(2);
        bool ok1 = false;
        bool ok2 = false;
        std::thread t1([&] {
            gate.arrive_and_wait();
            ok1 = app.commands().invoke("about.open", "{}").has_value();
        });
        std::thread t2([&] {
            gate.arrive_and_wait();
            ok2 = app.commands().invoke("about.open", "{}").has_value();
        });
        t1.join();
        t2.join();
        CHECK(ok1);
        CHECK(ok2);
        CHECK(app.window_count() == 2);
        CHECK(app.commands().invoke("about.open", "{}").has_value());
        CHECK(app.window_count() == 2);
    }

    loop->quit();
    ui_loop.join();

    std::printf("main_thread_dispatch_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
