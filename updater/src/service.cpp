#include "fns/updater/service.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <utility>

#include "base64.h"
#include "fns/crypto/sha512.h"
#include "fns/updater/install.h"
#include "fns/updater/version.h"

namespace fns::updater {
namespace {

// 由 (seed, 失败次数) 导出的确定性抖动：同输入同输出，用例可复算，也不引入进程级状态。
std::uint64_t jitter_draw(std::uint64_t seed, std::size_t failures) {
    std::uint64_t x = seed * 6364136223846793005ULL + failures * 1442695040888963407ULL + 1ULL;
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    return x;
}

}  // namespace

UpdaterService::UpdaterService(AutoUpdater updater, ServiceOptions options,
                               std::unique_ptr<ApplyStrategy> strategy)
    : updater_(std::move(updater)), options_(std::move(options)), strategy_(std::move(strategy)) {}

UpdaterService::~UpdaterService() { stop(); }

bool UpdaterService::check_in_flight() const {
    std::lock_guard<std::mutex> lock(mu_);
    return in_flight_;
}

std::size_t UpdaterService::consecutive_failures() const {
    std::lock_guard<std::mutex> lock(mu_);
    return failures_;
}

void UpdaterService::reset_failures() {
    std::lock_guard<std::mutex> lock(mu_);
    failures_ = 0;
    last_error_.reset();
}

std::chrono::seconds UpdaterService::next_delay(std::size_t consecutive_failures) const {
    const auto poll = updater_.options().poll_interval;
    if (consecutive_failures == 0) {
        return poll;
    }
    // 指数档：base << (n-1)，移位封顶防溢出，再夹到 max_backoff。
    constexpr int kMaxShift = 16;
    std::uint64_t backoff = options_.retry_backoff_base.count();
    const int shift = static_cast<int>(std::min<std::size_t>(consecutive_failures - 1, kMaxShift));
    if (backoff <= (0x7FFFFFFFFFFFFFFFULL >> shift)) {
        backoff <<= shift;
    } else {
        backoff = 0x7FFFFFFFFFFFFFFFULL;
    }
    const std::uint64_t cap = static_cast<std::uint64_t>(options_.max_backoff.count());
    backoff = std::min<std::uint64_t>(backoff, cap);
    // 抖动不超过本档的 1/8，且加完仍不越 cap。
    const std::uint64_t span = backoff / 8 + 1;
    const std::uint64_t jitter = jitter_draw(options_.jitter_seed, consecutive_failures) % span;
    return std::chrono::seconds(std::min<std::uint64_t>(backoff + jitter, cap));
}

void UpdaterService::emit_error(UpdateError error) {
    std::optional<UpdateError> previous;
    {
        std::lock_guard<std::mutex> lock(mu_);
        previous = last_error_;
        last_error_ = error;
    }
    if (options_.suppress_repeat_errors && previous && *previous == error) {
        return;  // 同一错误连续重复＝轮询面只报一次
    }
    UpdateEvent event;
    event.kind = UpdateEventKind::Error;
    event.error = error;
    events_.emit(event);
}

void UpdaterService::emit_cancelled(std::optional<UpdateInfo> info,
                                    const std::filesystem::path& package) {
    UpdateEvent event;
    event.kind = UpdateEventKind::Cancelled;
    event.info = std::move(info);
    event.package = package;
    events_.emit(event);
}

std::expected<std::optional<UpdateInfo>, UpdateError> UpdaterService::check_once() {
    UpdateEvent checking;
    checking.kind = UpdateEventKind::Checking;
    events_.emit(checking);

    auto checked = updater_.check_for_updates();
    if (!checked) {
        return std::unexpected(checked.error());
    }
    if (!checked->has_value()) {
        UpdateEvent up_to_date;
        up_to_date.kind = UpdateEventKind::UpToDate;
        events_.emit(up_to_date);
        return std::optional<UpdateInfo>{};
    }

    const UpdateInfo info = **checked;
    UpdateEvent available;
    available.kind = UpdateEventKind::Available;
    available.info = info;
    events_.emit(available);

    if (!updater_.options().auto_download) {
        return std::optional<UpdateInfo>(info);  // Q2：首轮默认不自动下包
    }

    UpdateEvent downloaded;
    downloaded.kind = UpdateEventKind::Downloaded;
    auto got = updater_.download_update(
        info, options_.platform, options_.arch,
        [this, &info](std::uint64_t received, std::uint64_t total) {
            UpdateEvent progress;
            progress.kind = UpdateEventKind::DownloadProgress;
            progress.info = info;
            progress.received = received;
            progress.total = total;
            events_.emit(progress);
        });
    if (!got) {
        return std::unexpected(got.error());
    }
    downloaded.package = got->path;
    downloaded.info = info;
    events_.emit(downloaded);
    return std::optional<UpdateInfo>(info);
}

std::expected<std::optional<UpdateInfo>, UpdateError> UpdaterService::tick() {
    {
        std::unique_lock<std::mutex> lock(mu_);
        if (in_flight_) {
            // 单飞：加入正在飞的那次检查，等它落账后复用结果，绝不再发一次 feed 请求。
            const std::uint64_t waited = generation_;
            cv_.wait(lock, [this, waited] { return generation_ != waited; });
            auto result = last_->result;
            if (result.has_value()) {
                return result;
            }
            return std::unexpected(result.error());
        }
        in_flight_ = true;
    }

    // 网络与落盘都在锁外：持锁跑完一次检查会让 stop() 与宿主线程一起卡住。
    auto result = check_once();

    {
        std::unique_lock<std::mutex> lock(mu_);
        if (result) {
            failures_ = 0;
        } else if (result.error() != UpdateError::Cancelled) {
            // 取消不计入失败：退避是给网络抖动准备的，宿主主动中止不该把它推高。
            ++failures_;
        }
        last_ = FlightResult{generation_ + 1, result};
        generation_ = last_->generation;
        in_flight_ = false;
        cv_.notify_all();
    }
    // 事件也发在锁外：emit_error 自己要取 mu_，且处理函数可能反查服务状态。
    if (!result) {
        if (result.error() == UpdateError::Cancelled) {
            emit_cancelled();
        } else {
            emit_error(result.error());
        }
    }
    return result;
}

bool UpdaterService::start() {
    const auto poll = updater_.options().poll_interval;
    if (poll.count() <= 0) {
        return false;  // Q2 默认：不轮询＝一条线程都不起
    }
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
        return true;  // 已在跑
    }
    stop_requested_.store(false);
    worker_ = std::thread([this] {
        while (!stop_requested_.load()) {
            auto cycle = tick();
            const std::size_t failures = consecutive_failures();
            const std::chrono::seconds delay = next_delay(cycle ? 0 : failures);
            std::unique_lock<std::mutex> lock(mu_);
            // 用条件变量而不是 sleep_for：stop() 落地即醒，不靠「等满一个周期」的余量。
            cv_.wait_for(lock, delay, [this] { return stop_requested_.load(); });
            lock.unlock();
        }
        running_.store(false);
    });
    return true;
}

void UpdaterService::stop() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        stop_requested_.store(true);
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    running_.store(false);
}

std::expected<std::filesystem::path, UpdateError> UpdaterService::quit_and_install(
    const DownloadResult& got, const UpdateInfo& info) {
    const auto policy = updater_.options().install_policy;
    if (policy == InstallPolicy::DeferredAtStartup) {
        // 退出路径只做一件事：把成品和它的摘要证据留下。装与重启发生在下一次启动早期。
        PendingInstall entry;
        entry.package = got.path;
        entry.version = format_version(info.version);
        entry.sha512_b64 = base64_encode(std::span<const std::byte>(got.digest.data(),
                                                                   got.digest.size()));
        auto written = write_pending_install(updater_.downloader().download_dir(), entry);
        if (!written) {
            return std::unexpected(written.error());
        }
        return got.path;
    }

    if (!strategy_) {
        return std::unexpected(UpdateError::ApplyUnsupported);
    }
    if (policy == InstallPolicy::RelaunchNow && options_.relaunch_exe.empty()) {
        return std::unexpected(UpdateError::ApplyUnsupported);
    }

    UpdateEvent applying;
    applying.kind = UpdateEventKind::Applying;
    applying.package = got.path;
    applying.info = info;
    events_.emit(applying);

    auto applied = apply_update(got.path, *strategy_);
    if (!applied) {
        // 中止（pre_apply 否决／宿主 stop）走独立事件：过去这里静默吞掉，宿主收不到任何回执。
        if (applied.error() == UpdateError::Cancelled) {
            emit_cancelled(info, got.path);
        } else {
            emit_error(applied.error());
        }
        return std::unexpected(applied.error());
    }
    UpdateEvent done;
    done.kind = UpdateEventKind::Applied;
    done.package = *applied;
    done.info = info;
    events_.emit(done);

    if (policy == InstallPolicy::RelaunchNow) {
        // 成功不返回；回到这里＝没起来，安装本身仍算完成，由宿主自己决定怎么退出。
        relaunch(options_.relaunch_exe, options_.relaunch_argv);
    }
    return applied;
}

std::expected<DeferredInstallOutcome, UpdateError> UpdaterService::install_pending_at_startup() {
    if (!strategy_) {
        // 没有策略就不该把包装上——标记留着，等宿主把策略交进来。
        return std::unexpected(UpdateError::ApplyUnsupported);
    }
    auto outcome = fns::updater::install_pending_at_startup(updater_.downloader().download_dir(),
                                                            *strategy_, options_.relaunch_exe,
                                                            options_.relaunch_argv);
    if (outcome && outcome->installed) {
        UpdateEvent done;
        done.kind = UpdateEventKind::Applied;
        done.package = outcome->path;
        events_.emit(done);
    } else if (!outcome) {
        if (outcome.error() == UpdateError::Cancelled) {
            // 取消＝标记按设计留着，所以能把成品路径一并交出去：宿主据此提示「下次启动再装」。
            std::filesystem::path package;
            auto entry = read_pending_install(updater_.downloader().download_dir());
            if (entry && entry->has_value()) {
                package = (*entry)->package;
            }
            emit_cancelled({}, package);
        } else {
            emit_error(outcome.error());
        }
    }
    return outcome;
}

}  // namespace fns::updater
