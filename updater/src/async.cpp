// WP-12 异步取包面的实现：线程＋停止令牌＋终态交付，取包本身一律走 UpdateDownloader::download。
#include "fns/updater/async.h"

#include <memory>
#include <string>
#include <utility>

#include "fns/updater/download.h"
#include "fns/updater/error.h"
#include "fns/updater/events.h"
#include "fns/updater/manifest.h"

namespace fns::updater {
namespace {

// 工作线程真正持有的输入：全部是副本，故宿主对象在发起之后析构也不悬挂。
// 停止令牌不放进 Job——它在 State 里，由宿主线程置位、工作线程只读。
struct DownloadJob {
    UpdateDownloader downloader;
    UpdateInfo info;
    std::string platform;
    std::string arch;
    DownloadProgress on_progress;
    DownloadDone on_done;
    UpdateEventBus* bus = nullptr;
};

// 终态分路：取消＝update-cancelled，其余＝error；成功＝downloaded。与 UpdaterService::tick
// （service.cpp 的 176-181 那段）同一映射，只在这里判一次，宿主不必再抄一遍。
// 游标与待装标记一律不动——本层既拿不到 Keyring 也拿不到 ReleaseStateStore。
void emit_terminal(UpdateEventBus& bus, const UpdateInfo& info,
                   const std::expected<DownloadResult, UpdateError>& result) {
    UpdateEvent event;
    event.info = info;
    if (result.has_value()) {
        event.kind = UpdateEventKind::Downloaded;
        event.package = result->path;
        bus.emit(event);
        return;
    }
    if (result.error() == UpdateError::Cancelled) {
        event.kind = UpdateEventKind::Cancelled;
        bus.emit(event);
        return;
    }
    event.kind = UpdateEventKind::Error;
    event.error = result.error();
    bus.emit(event);
}

}  // namespace

// State 只由句柄独占（unique_ptr），故它的析构必然发生在宿主线程上：
// 若把它做成 shared_ptr 并被工作线程捕获，最后一个引用可能在线程自己的收尾里释放，
// 那时 join 自己＝std::system_error。这条布局是按「析构必须能 join」倒推出来的，不是风格选择。
struct AsyncDownload::State {
    std::mutex mu;
    std::condition_variable cv;
    bool finished = false;
    std::optional<std::expected<DownloadResult, UpdateError>> result;
    std::stop_source stop;
    std::thread worker;

    // 析构＝请求停止 + join：返回后工作线程必然已停。未发起过（worker 空）即 no-op。
    ~State() {
        stop.request_stop();
        if (worker.joinable()) {
            worker.join();
        }
    }
};

AsyncDownload::AsyncDownload() noexcept = default;
AsyncDownload::AsyncDownload(std::unique_ptr<State> state) : state_(std::move(state)) {}
AsyncDownload::AsyncDownload(AsyncDownload&&) noexcept = default;
AsyncDownload& AsyncDownload::operator=(AsyncDownload&&) noexcept = default;
AsyncDownload::~AsyncDownload() = default;

bool AsyncDownload::done() const {
    if (!state_) {
        return true;
    }
    const std::lock_guard<std::mutex> lock(state_->mu);
    return state_->finished;
}

void AsyncDownload::cancel() noexcept {
    if (state_) {
        state_->stop.request_stop();
    }
}

std::expected<DownloadResult, UpdateError> AsyncDownload::get() {
    if (!state_) {
        // 空句柄＝没有事在飞。按「已取消」交付，而不是挂死或抛异常。
        return std::unexpected(UpdateError::Cancelled);
    }
    std::unique_lock<std::mutex> lock(state_->mu);
    state_->cv.wait(lock, [this] { return state_->finished; });
    // 结果只读不回写：可重复调用，每次同值。
    return *state_->result;
}

AsyncDownload download_update_async(const AutoUpdater& updater, const UpdateInfo& info,
                                    AsyncDownloadOptions options) {
    auto job = std::make_shared<DownloadJob>(
        DownloadJob{updater.downloader(), info, std::string(options.platform),
                    std::string(options.arch), std::move(options.on_progress),
                    std::move(options.on_done), options.bus});

    auto state = std::make_unique<AsyncDownload::State>();
    AsyncDownload::State* raw = state.get();
    AsyncDownload handle(std::move(state));

    raw->worker = std::thread([raw, job] {
        // 进度一律原样转发：既交给宿主回调，也（接了 bus 时）发 download-progress。
        // 本层不判断「是否末次」——末次进度只在摘要校验通过后由下载层发出（download.h:24）。
        DownloadProgress progress;
        if (job->on_progress || job->bus) {
            progress = [job](std::uint64_t received, std::uint64_t total) {
                if (job->on_progress) {
                    job->on_progress(received, total);
                }
                if (job->bus) {
                    UpdateEvent event;
                    event.kind = UpdateEventKind::DownloadProgress;
                    event.info = job->info;
                    event.received = received;
                    event.total = total;
                    job->bus->emit(event);
                }
            };
        }
        const std::expected<DownloadResult, UpdateError> result =
            job->downloader.download(job->info, job->platform, job->arch, progress,
                                     raw->stop.get_token());
        // 顺序契约：终态事件先落地 → 再公布结果 → 最后才调完成回调。
        // 于是宿主从 get()／done() 醒来时事件序列必然完整（否则订阅表要等到结果之后才更新，
        // 用例读 kinds 就是竞态）；而回调里再取一次结果也不会自锁，因为 finished 此时已置位。
        if (job->bus) {
            emit_terminal(*job->bus, job->info, result);
        }
        {
            const std::lock_guard<std::mutex> lock(raw->mu);
            raw->result = result;
            raw->finished = true;
        }
        raw->cv.notify_all();
        if (job->on_done) {
            job->on_done(result);
        }
    });
    return handle;
}

}  // namespace fns::updater
