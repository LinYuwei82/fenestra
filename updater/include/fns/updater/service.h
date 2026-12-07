#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "fns/updater/apply.h"
#include "fns/updater/download.h"
#include "fns/updater/error.h"
#include "fns/updater/events.h"
#include "fns/updater/install.h"
#include "fns/updater/manifest.h"
#include "fns/updater/updater.h"

namespace fns::updater {

// 服务侧的调度参数。宿主侧开关（渠道、轮询、自动下载）在 UpdaterOptions 里，
// 这里只放「怎么调度」与「怎么退避」——首轮两者都是关的（裁决 Q2）。
struct ServiceOptions {
    // 失败退避基数：第 n 次连续失败等 base<<min(n-1,16)，再封顶 max_backoff。
    std::chrono::seconds retry_backoff_base{60};
    std::chrono::seconds max_backoff{3600};
    // 抖动取 [0, 退避值/8]，由 (seed, 失败次数) 决定而非全局状态：
    // 纯函数＝用例可复算，也保证同一次失败在任何进程里得到同一档位。
    std::uint64_t jitter_seed = 0;
    // 同一错误码连续重复时只发一次 Error 事件（轮询面防刷屏）；错误码变化即重新上报。
    bool suppress_repeat_errors = true;
    // 产物选择：宿主探测的平台／架构串（"macos"/"x64" 等，与清单 files[].platform 同形）。
    std::string platform;
    std::string arch;
    // RelaunchNow 档的重启目标与参数；留空＝不自动重启（调用方自己传，框架不猜宿主怎么起）。
    std::filesystem::path relaunch_exe;
    std::vector<std::string> relaunch_argv;
};

// 把 AutoUpdater 包成「有事件、有调度、有安装策略」的一等对象。
//
// 线程模型：tick() 是同步入口（后台线程只是按 next_delay 反复调它），因此轮询逻辑
// 可以在用例里直接驱动，不需要真实等待；start()/stop() 只负责那条定时器线程。
// 单飞（single-flight）：并发进来的调用共用同一次网络检查，后来者阻塞等结果并复用，
// 绝不在网络上并发打两个同样的 feed。
class UpdaterService {
   public:
    // strategy 可为空：空＝本服务只做检查与下载，不承诺安装（quit_and_install 报 ApplyUnsupported）。
    UpdaterService(AutoUpdater updater, ServiceOptions options = {},
                   std::unique_ptr<ApplyStrategy> strategy = nullptr);
    ~UpdaterService();

    UpdaterService(const UpdaterService&) = delete;
    UpdaterService& operator=(const UpdaterService&) = delete;

    AutoUpdater& updater() noexcept { return updater_; }
    const AutoUpdater& updater() const noexcept { return updater_; }
    const ServiceOptions& options() const noexcept { return options_; }
    UpdateEventBus& events() noexcept { return events_; }

    // 一次轮询周期：检查 →（按 auto_download）下载。事件按阶段发出。
    // 返回值＝候选版本（nullopt＝服务端没有新东西）；错误＝对应阶段失败，同样已发 Error 事件。
    std::expected<std::optional<UpdateInfo>, UpdateError> tick();

    // 单飞状态：true＝此刻有检查在飞（用例可据此断言「后来者没再发请求」）。
    bool check_in_flight() const;

    // 定时器线程。poll_interval==0（Q2 默认）＝不起线程，start() 直接返回 false。
    bool start();
    void stop();
    bool running() const noexcept { return running_.load(); }

    // 第 n 次连续失败之后该等多久（纯函数，n=0 即周期档）。
    std::chrono::seconds next_delay(std::size_t consecutive_failures) const;

    // 已下载成品按安装策略落地：
    //   DeferredAtStartup（默认）＝只写待装标记，退出一行安装代码都不做；
    //   ImmediateOnQuit＝当场装完（Applying→Applied），宿主随后正常退出；
    //   RelaunchNow＝当场装完并重启（options.relaunch_exe 为空＝ApplyUnsupported，框架不猜宿主怎么起）。
    std::expected<std::filesystem::path, UpdateError> quit_and_install(const DownloadResult& got,
                                                                      const UpdateInfo& info);

    // DeferredAtStartup 的补装入口（宿主在启动早期调用）。
    std::expected<DeferredInstallOutcome, UpdateError> install_pending_at_startup();

    // 连续失败计数（持锁读：定时器线程与宿主线程都会碰它）。
    std::size_t consecutive_failures() const;
    void reset_failures();

   private:
    struct FlightResult {
        std::uint64_t generation = 0;
        std::expected<std::optional<UpdateInfo>, UpdateError> result{std::optional<UpdateInfo>{}};
    };

    std::expected<std::optional<UpdateInfo>, UpdateError> check_once();
    void emit_error(UpdateError error);
    // 中止事件：与 emit_error 分路，不进 last_error_／不参与重复抑制（取消是宿主意图，不是故障）。
    void emit_cancelled(std::optional<UpdateInfo> info = {},
                        const std::filesystem::path& package = {});

    AutoUpdater updater_;
    ServiceOptions options_;
    std::unique_ptr<ApplyStrategy> strategy_;
    UpdateEventBus events_;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    bool in_flight_ = false;
    std::uint64_t generation_ = 0;
    std::optional<FlightResult> last_;
    std::size_t failures_ = 0;
    std::optional<UpdateError> last_error_;

    std::atomic<bool> running_{false};
    std::atomic<bool> stop_requested_{false};
    std::thread worker_;
};

}  // namespace fns::updater
