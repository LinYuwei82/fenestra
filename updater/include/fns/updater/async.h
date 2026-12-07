#pragma once
// WP-12 异步取包面：给「要在 UI 线程之外跑下载」的宿主一根句柄，而不是第二套下载实现。
//
// 真源仍是 AutoUpdater::download_update → UpdateDownloader::download（同步，已带进度与
// std::stop_token）。本层只做三件事：起线程、转停止令牌、交付终态。因此——
//   • 信任顺序不经本层（拿的是已过信任根的 UpdateInfo，与原同步入口同一入参形态）；
//   • 游标推进点不经本层（check_for_updates 里走完，这里一行都不碰）；
//   • 档位差异不经本层（Simple／High 的分叉只在 updater.cpp 的 make_download_policy）。
// 结果值与同参同步调用逐格相同（path／bytes／digest 与错误码），用例按这条钉死。
#include <condition_variable>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "fns/updater/download.h"
#include "fns/updater/error.h"
#include "fns/updater/events.h"
#include "fns/updater/manifest.h"
#include "fns/updater/updater.h"

namespace fns::updater {

// 终态交付回调：在工作线程上调用，参数＝与同步入口同形的结果。可留空＝只用 get() 取。
using DownloadDone = std::function<void(const std::expected<DownloadResult, UpdateError>&)>;

// 异步取包的入参，与 AutoUpdater::download_update 一一对应（只是把回调与事件面摊开）。
// platform／arch 由本层转存为 std::string，故传临时串视图也安全。
struct AsyncDownloadOptions {
    std::string_view platform;
    std::string_view arch;
    DownloadProgress on_progress;   // 空＝不转发进度
    DownloadDone on_done;           // 空＝只用 get() 取终态
    UpdateEventBus* bus = nullptr;  // 非空＝按 UpdaterService::tick 的同一分路发事件
};

// 异步句柄。生命周期契约（本模块按此实现并由用例钉住）：
//   • 移动语义，不拷贝；空句柄（默认构造）＝没发起过任何事，所有查询返回「无结果」而非挂死；
//   • cancel() 只置停止令牌：下载层在检查点以 UpdateError::Cancelled 收尾，
//     接了 bus 时终态走 update-cancelled，不发 error；
//   • 析构＝request_stop + join：析构返回后工作线程必然已停，不存在悬挂的 this／State。
//     代价＝取消一次大包的收尾时间会算在析构那一刻，宿主若要异步收尾就先 get() 再让句柄出作用域；
//   • bus 非空时，宿主须保证 bus 比句柄活得久（与 UpdateEventBus::Subscription 同规）：
//     先销毁句柄（join 完）再销毁 bus 才是安全顺序。
//   • 交付次序＝终态事件 → 结果置位 → 完成回调：于是宿主从 get()／done() 醒来时事件序列
//     必然完整，而在回调里再取一次结果也不会自锁。
class AsyncDownload {
   public:
    // 默认构造＝空句柄；定义放在 async.cpp，因为 State 在本头里只是前向声明，
    // unique_ptr 的析构要到看见 State 定义处才能实例化。
    AsyncDownload() noexcept;
    AsyncDownload(AsyncDownload&&) noexcept;
    AsyncDownload& operator=(AsyncDownload&&) noexcept;
    // 停止＋收尾都在 State 析构里做完（见 async.cpp）：析构返回即工作线程已 join。
    ~AsyncDownload();

    // 是否真的发起过下载。
    bool valid() const noexcept { return state_ != nullptr; }

    // 非阻塞：终态是否已就绪。空句柄返回 true（没有事在飞，get() 立即返回）。
    bool done() const;

    // 置停止令牌（幂等）。不等待收尾——要等收尾用 get() 或让句柄析构。
    void cancel() noexcept;

    // 阻塞到终态并返回结果。可重复调用，每次都得到同一份值（结果缓存在 State 里）。
    std::expected<DownloadResult, UpdateError> get();

   private:
    struct State;
    explicit AsyncDownload(std::unique_ptr<State> state);

    std::unique_ptr<State> state_;

    friend AsyncDownload download_update_async(const AutoUpdater&, const UpdateInfo&,
                                               AsyncDownloadOptions);
};

// 在 AutoUpdater 的下载器上异步取包。返回的句柄即便被销毁，下载也不会留在后台跑。
// 说明：工作线程持有的是 downloader() 的**副本**（其成员只有 shared_ptr 客户端＋目录＋策略）
// 与 info 的副本，故发起之后原 AutoUpdater／宿主对象析构也不悬挂。
AsyncDownload download_update_async(const AutoUpdater& updater, const UpdateInfo& info,
                                    AsyncDownloadOptions options);

}  // namespace fns::updater
