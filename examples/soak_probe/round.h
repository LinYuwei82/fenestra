#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/security.h"
#include "fns/kernel/webview.h"
#include "mutation.h"
#include "verdict.h"

namespace fns::soak {

// 长跑工作负载（#12 长跑半边）：一轮内跑完 invoke／event／dialog／窗口建销／受控
// 子进程五个平面，再采样。观测只走公开 API（include/fns/**），不改内核与平台代码。
//
// 线程模型（关键判据，勿凭直觉改）：Runtime 的 ui_thread_id_ 在构造时捕获「构造它
// 的线程」（src/kernel/runtime.cpp 构造函数首段），宿主档必须让 Runtime 在进程主线程
// 构造并留在主线程进 run()，否则 platform().post 投到主队列、执行线程与
// ui_thread_id_ 不一致，窗口与对话框面全部失真。轮次本体跑在工作线程，一切触碰
// 窗口的动作经 post 回 UI 线程并有界等待；null 后端的 post 就地执行，同一段代码直接成立。

struct Options {
    long long duration_s = 7200;  // 判据原文：≥2h
    long long interval_s = 30;
    bool host_platform = true;   // false＝null 后端，无显示依赖（CI 档）
    PlaneFlags planes;
    Mutate mutate = Mutate::kNone;
    std::string label = "soak";
    int churn_windows = 1;       // 每轮创建并销毁的窗口数（0＝关窗平面不跑）
    bool churn_load = true;      // churn 窗口是否真的导航（拉起渲染进程）
    bool reload_main = false;    // 每轮重启主窗 WebView（start 会放开重启上限）
    bool notify = false;         // 系统通知平面（会弹真实通知，默认关）
    bool dialog_native = false;  // 真弹模态面板：会阻塞 UI 线程，需人工值守，默认关
    int ui_wait_ms = 8000;       // 单次回投的有界等待
    int settle_ms = 150;         // 每轮末等待槽位回收的时间
    Thresholds thresholds;
};

// 假 WebView：驱动真实 IPC 桥但不需要渲染进程（leak_probe 同法）。下行帧只计数。
class CountingWebView final : public fns::kernel::WebView {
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
    void post_text(std::string_view) override { frames_.fetch_add(1, std::memory_order_relaxed); }

    void fire(std::string_view raw) {
        if (message_cb_) {
            message_cb_(raw);
        }
    }
    std::uint64_t frames() const { return frames_.load(std::memory_order_relaxed); }

   private:
    fns::kernel::MessageCallback message_cb_;
    std::atomic<std::uint64_t> frames_{0};
};

// 只读探针结果（写进 fns_soak 头部，证明观测面真的存在而非空转）。
struct RuntimeProbe {
    bool runtime_up = false;
    bool ui_thread_identity = false;
    std::size_t windows = 0;
};

class Workload {
   public:
    explicit Workload(Options options);
    ~Workload();

    Workload(const Workload&) = delete;
    Workload& operator=(const Workload&) = delete;

    // 构造 Runtime（必须在将来充当 UI 线程的线程上调用）＋注册观测用命令面。
    // 失败时 error 给出原因；no_desktop 为真表示宿主后端起不来＝无交互桌面。
    bool start(std::string& error, bool& no_desktop);

    // 跑一轮：五个平面 + 变异注入 + 采样，返回该轮记录（供曲线与判定）。
    Record run_round(int round, long long t_ms);

    // 收尾：排空请求表、停执行器、还原变异驻留物；返回终态 pending。
    std::uint64_t finish();

    // 平台 UI 回路是否真的泵过（宿主后端无人执行投递＝曲线全失真，必须记不可判定）。
    bool ui_pumped() const { return ui_ticks_.load() > 0; }
    // 对话框真源判定表（逐分支计数，CI 不可达分支也如实落档）。
    std::string dialog_table() const;
    // 请求主循环退出（宿主档由轮次线程调用；null 档无主循环，只走 finish）。
    void request_quit();
    // 宿主档：进入平台主循环。必须在构造 Runtime 的同一线程调用（UI 线程判据）。
    int run_loop();
    bool host_profile() const { return options_.host_platform; }
    RuntimeProbe probe() const;
    std::uint64_t frames() const { return bridge_view_.frames(); }

   private:
    void run_ipc_plane();
    void run_event_plane();
    void run_window_plane();
    void run_dialog_plane();
    void run_subprocess_plane();
    void observe_on_ui_thread();
    // 投递到平台 UI 线程并有界等待其执行；返回是否真的跑过。
    bool post_and_wait(std::function<void()> body);
    void register_probe_commands();

    Options options_;
    std::unique_ptr<fns::kernel::Runtime> runtime_;

    // 命令面挂在 Runtime 自己的注册表／安全策略／事件总线上（公开访问器），
    // 桥接层用假 WebView 驱动，避免依赖真实渲染进程。
    fns::kernel::CommandRegistry* commands_ = nullptr;
    fns::kernel::CapabilityPolicy* security_ = nullptr;
    fns::kernel::EventBus* events_ = nullptr;
    CountingWebView bridge_view_;
    std::unique_ptr<fns::kernel::CommandExecutor> executor_;
    std::unique_ptr<fns::kernel::IpcBridge> bridge_;
    std::uint32_t next_frame_id_ = 1;

    // UI 线程回写的观测量（采样线程只读原子量）。
    std::atomic<std::uint64_t> ui_ticks_{0};
    std::atomic<std::uint64_t> live_windows_{0};
    std::atomic<std::uint64_t> live_webviews_{0};
    std::atomic<std::uint64_t> slots_{0};
    std::atomic<std::uint64_t> invoke_ok_{0};
    std::atomic<std::uint64_t> events_delivered_{0};
    std::atomic<std::uint64_t> windows_churned_{0};
    std::atomic<std::uint64_t> subprocess_rounds_{0};
    std::atomic<std::uint64_t> pending_requests_{0};
    std::atomic<std::int64_t> subscribers_{0};
    std::uint64_t subscriber_baseline_ = 0;

    // 对话框平面逐分支计数（真源判定表）。
    std::atomic<std::uint64_t> dialog_invalid_rejected_{0};
    std::atomic<std::uint64_t> dialog_wrong_thread_{0};
    std::atomic<std::uint64_t> dialog_not_found_{0};
    std::atomic<std::uint64_t> dialog_not_supported_{0};
    std::atomic<std::uint64_t> dialog_accepted_{0};
    std::atomic<std::uint64_t> dialog_unexpected_accept_{0};

    int round_tag_ = 0;
    bool finished_ = false;
    Mutation mutation_;
};

}  // namespace fns::soak
