// 长跑工作负载的生命周期面：构造 Runtime、注册观测命令、逐轮调度、收尾拆除。
// 五个平面的实现见 planes.cpp（拆文件以守 500 行门槛）。
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

#include "fns/kernel/log.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/shell_commands.h"
#include "fixtures.h"
#include "round.h"
#include "sample.h"

namespace fns::soak {

Workload::Workload(Options options) : options_(std::move(options)) {}

Workload::~Workload() { (void)finish(); }

bool Workload::post_and_wait(std::function<void()> body) {
    if (runtime_ == nullptr) {
        return false;
    }
    struct Latch {
        std::mutex mu;
        std::condition_variable cv;
        bool fired = false;
    };
    auto latch = std::make_shared<Latch>();
    auto task = std::make_shared<std::function<void()>>(std::move(body));
    runtime_->platform().post([latch, task] {
        if (*task) {
            (*task)();
        }
        {
            std::lock_guard<std::mutex> lock(latch->mu);
            latch->fired = true;
        }
        latch->cv.notify_all();
    });
    std::unique_lock<std::mutex> lock(latch->mu);
    // 有界等待：忘泵或死锁时本函数变「慢红」而不是把整轮挂死（结构门优先于毫秒余量）。
    const bool fired = latch->cv.wait_for(lock, std::chrono::milliseconds(options_.ui_wait_ms),
                                          [&] { return latch->fired; });
    if (fired) {
        ui_ticks_.fetch_add(1);
    }
    return fired;
}

void Workload::register_probe_commands() {
    // 宿主命令面：sync_ok 的快速命令 + 占工作线程的慢命令 + 协作取消路径。
    fns::kernel::CommandDescriptor echo;
    echo.name = "soak.echo";
    echo.capability = "soak.echo";
    echo.exec_on = fns::kernel::ExecOn::Worker;
    echo.sync_ok = true;
    echo.timeout_ms = 5000;
    echo.handler = [](std::string_view payload) -> fns::kernel::CommandResult {
        return std::string(payload);
    };
    (void)commands_->add(std::move(echo));

    fns::kernel::CommandDescriptor slow;
    slow.name = "soak.slow";
    slow.capability = "soak.slow";
    slow.exec_on = fns::kernel::ExecOn::Worker;
    slow.timeout_ms = 5000;
    slow.handler = [](std::string_view) -> fns::kernel::CommandResult {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        return "slow";
    };
    (void)commands_->add(std::move(slow));

    // 阻塞至被取消：验证 Cancel 帧能把请求表清干净（不残留＝本探针的断言点）。
    fns::kernel::CommandDescriptor hang;
    hang.name = "soak.hang";
    hang.capability = "soak.hang";
    hang.exec_on = fns::kernel::ExecOn::Worker;
    hang.timeout_ms = 5000;
    hang.handler = [](std::string_view) -> fns::kernel::CommandResult {
        for (int spin = 0; spin < 200; ++spin) {
            if (fns::kernel::current_command_context().cancel.stop_requested()) {
                return std::unexpected(fns::kernel::CommandError{
                    fns::kernel::Status::Failed, "cancelled by probe"});
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return "not-cancelled";
    };
    (void)commands_->add(std::move(hang));

    security_->allow("soak.echo");
    security_->allow("soak.slow");
    security_->allow("soak.hang");
    // 内置命令经帧路径调用时同样要能力放行（默认拒绝）。
    security_->allow("window.set_dirty");

    // 受控子进程白名单：模板与 payload 同源，见 fixtures.cpp。
    (void)fns::kernel::register_shell_commands(*commands_, soak_shell_options());
    security_->allow("shell.execute");
    security_->allow("shell.spawn");
    security_->allow("shell.kill");
}

bool Workload::start(std::string& error, bool& no_desktop) {
    no_desktop = false;
    fns::kernel::RuntimeConfig config;
    config.app_id = "fenestra.soak_probe";
    config.window.title = "fenestra soak probe";
    config.window.width = 480;
    config.window.height = 320;
    config.start_html = "<!doctype html><html><body>soak</body></html>";
    // 崩溃处理器会改写信号栈，长跑曲线不需要它；关掉避免与判定互相污染。
    config.crash_handler_enabled = false;
    config.quit_guard.enabled = false;
    // 关窗面每轮建销，绝不能被「最后一个窗口关闭」判成退出。
    config.exit_on_last_window_closed = false;
    config.ipc_workers = 2;
    if (options_.reload_main) {
        // 默认上限 3 次会先掐死重载平面：本探针要的是长时间反复重建。
        config.webview_max_restarts = 1u << 24;
    }

    std::unique_ptr<fns::kernel::Platform> platform;
    if (!options_.host_platform) {
        platform = fns::kernel::make_null_platform();
    } else {
#if defined(_WIN32)
        platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
        platform = fns::kernel::make_cocoa_platform();
#else
        platform = fns::kernel::make_x11_platform();
#endif
    }

    runtime_ = std::make_unique<fns::kernel::Runtime>(std::move(config), std::move(platform));
    if (!runtime_->initialize()) {
        error = options_.host_platform ? "宿主后端 initialize 失败（无桌面会话或渲染后端不可用）"
                                       : "null 后端 initialize 失败";
        no_desktop = options_.host_platform;
        runtime_.reset();
        return false;
    }
    commands_ = &runtime_->commands();
    security_ = &runtime_->security();
    events_ = &runtime_->events();
    register_probe_commands();

    executor_ = std::make_unique<fns::kernel::CommandExecutor>(2);
    auto post_to_ui = [this](std::function<void()> task) {
        fns::kernel::Platform& platform = runtime_->platform();
        if (platform.running_on_ui_thread()) {
            if (task) {
                task();
            }
            return;
        }
        platform.post(std::move(task));
    };
    // 桥接层用假 WebView 驱动：完整 invoke／响应／事件帧回路不依赖渲染进程。
    bridge_ = fns::kernel::make_kernel_ipc_bridge(*commands_, *security_, *events_, bridge_view_,
                                                  executor_.get(), post_to_ui, 0, runtime_.get());
    subscriber_baseline_ = events_->subscriber_count("soak.tick");
    return true;
}

Record Workload::run_round(int round, long long t_ms) {
    round_tag_ = round;
    if (options_.planes.invoke) {
        run_ipc_plane();
    }
    if (options_.planes.event) {
        run_event_plane();
    }
    if (options_.planes.window) {
        run_window_plane();
    }
    if (options_.planes.dialog) {
        run_dialog_plane();
    }
    if (options_.planes.subprocess) {
        run_subprocess_plane();
    }
    std::string note;
    (void)mutation_.apply(options_.mutate, round, note);

    Record record;
    record.sample = take_sample(t_ms, round);
    record.state.live_windows = static_cast<int>(live_windows_.load());
    record.state.live_webviews = static_cast<int>(live_webviews_.load());
    record.state.slots = static_cast<int>(slots_.load());
    record.state.pending = static_cast<long long>(pending_requests_.load());
    record.state.subscribers = static_cast<long long>(subscribers_.load());
    record.state.invoke_ok = static_cast<long long>(invoke_ok_.load());
    record.state.events = static_cast<long long>(events_delivered_.load());
    record.state.churned = static_cast<long long>(windows_churned_.load());
    record.state.subproc = static_cast<long long>(subprocess_rounds_.load());
    record.state.dialog_bad_accept = static_cast<long long>(dialog_unexpected_accept_.load());
    record.state.ui_pumped = ui_pumped();
    return record;
}

std::uint64_t Workload::finish() {
    if (finished_) {
        return pending_requests_.load();
    }
    finished_ = true;
    if (executor_) {
        // 先排空在途请求，再停线程池：pending 必须回到 0 才算请求表不滞留。
        for (int spin = 0; spin < 250 && executor_->pending_count() != 0; ++spin) {
            sleep_ms(20);
        }
        pending_requests_.store(static_cast<std::uint64_t>(executor_->pending_count()));
        executor_->stop();
    }
    if (runtime_) {
        // 终态对象图读数：桥接层与执行器还在时读，反映「跑完一轮后」的真实驻留。
        observe_on_ui_thread();
    }
    mutation_.clear();
    // 拆除序：桥接层（持命令与 WebView 引用）→ 执行器（其工作线程回调会触碰桥）→ Runtime。
    bridge_.reset();
    executor_.reset();
    runtime_.reset();
    return pending_requests_.load();
}

void Workload::request_quit() {
    if (runtime_ == nullptr) {
        return;
    }
    runtime_->platform().post([this] { runtime_->quit(); });
}

int Workload::run_loop() {
    if (runtime_ == nullptr) {
        return 4;
    }
    return runtime_->run();
}

std::string Workload::dialog_table() const {
    return "wrong_thread=" + std::to_string(dialog_wrong_thread_.load()) +
           " invalid_rejected=" + std::to_string(dialog_invalid_rejected_.load()) +
           " not_found=" + std::to_string(dialog_not_found_.load()) +
           " not_supported=" + std::to_string(dialog_not_supported_.load()) +
           " accepted=" + std::to_string(dialog_accepted_.load()) +
           " unexpected_accept=" + std::to_string(dialog_unexpected_accept_.load()) +
           " native=" + bool_str(options_.dialog_native);
}

RuntimeProbe Workload::probe() const {
    RuntimeProbe result;
    result.runtime_up = runtime_ != nullptr;
    if (runtime_ == nullptr) {
        return result;
    }
    result.windows = runtime_->window_count();
    result.ui_thread_identity = runtime_->platform().running_on_ui_thread();
    return result;
}

}  // namespace fns::soak
