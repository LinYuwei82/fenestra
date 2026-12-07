// WP-12 异步取包面用例：真源仍是同步下载器，故这里只钉封装自己该负责的三件事——
// ①取消的终态只走 update-cancelled，绝不出现 error 格子；②同参异步结果与同步结果逐格同值
// （含路径名／字节数／摘要／进度序列）；③生命周期不悬挂（宿主对象先死仍能出成品；句柄先死
// 则线程在析构里排空，回调不可能在宿主清理之后复活）。外加空句柄与重复取结果的形态面。
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "download_test_support.h"
#include "fns/updater/async.h"
#include "fns/updater/error.h"
#include "fns/updater/events.h"
#include "fns/updater/updater.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// 错误码也要钉：本面最容易出的错是「把取消当失败」或「把失败当取消」，只看 has_value 分不开。
#define CHECK_ERR(expr, want, label)                                                     \
    do {                                                                                 \
        const auto outcome = (expr);                                                     \
        const std::string got =                                                          \
            outcome.has_value() ? std::string("<value>")                                 \
                                : std::string(fns::updater::to_string(outcome.error()));  \
        if (!outcome.has_value() && outcome.error() == (want)) {                          \
            break;                                                                       \
        }                                                                                \
        std::fprintf(stderr, "FAIL %s: 期望 %s，实际 %s\n", std::string(label).c_str(),  \
                     std::string(fns::updater::to_string(want)).c_str(), got.c_str());   \
        ++g_failures;                                                                    \
    } while (false)

using namespace fns_dl_test;
using fns::updater::AsyncDownload;
using fns::updater::AsyncDownloadOptions;
using fns::updater::AutoUpdater;
using fns::updater::UpdateError;
using fns::updater::UpdateEvent;
using fns::updater::UpdateEventBus;
using fns::updater::UpdateEventKind;
using fns::updater::UpdaterOptions;

// 句柄只该是移动语义的：可复制＝两个句柄各自 join 同一线程，是未定义行为。
static_assert(!std::is_copy_constructible_v<AsyncDownload> &&
                  std::is_move_constructible_v<AsyncDownload>,
              "AsyncDownload 必须是 move-only");

// 有界门：用例用它决定工作线程何时放行，故取消／析构类断言不靠睡眠碰时序。
// 两侧上界都只是为了「忘了开／忘了等」退化成慢用例而不是挂死；正常路径立即返回。
class Gate {
   public:
    // 工作线程侧：报告自己已到达，然后等宿主放行。
    void arrive_and_wait() {
        {
            const std::lock_guard<std::mutex> lock(mu_);
            entered_ = true;
        }
        cv_.notify_all();  // 漏掉这句＝宿主只能靠超时醒来，而线程早已继续跑完
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait_for(lock, std::chrono::milliseconds(300), [this] { return opened_; });
    }
    // 宿主侧：确认线程已停在闸门前（于是「之后的析构」发生在飞行途中，时序确定）。
    bool wait_until_entered() {
        std::unique_lock<std::mutex> lock(mu_);
        return cv_.wait_for(lock, std::chrono::seconds(2), [this] { return entered_; });
    }
    void open() {
        {
            const std::lock_guard<std::mutex> lock(mu_);
            opened_ = true;
        }
        cv_.notify_all();
    }
    bool opened() const {
        const std::lock_guard<std::mutex> lock(mu_);
        return opened_;
    }

   private:
    mutable std::mutex mu_;
    std::condition_variable cv_;
    bool entered_ = false;
    bool opened_ = false;
};

// 事件序列记录器：钉的是「格子名顺序」，取消面要求有 update-cancelled 且无 error。
class Recorder {
   public:
    explicit Recorder(UpdateEventBus& bus) {
        handle_ = bus.subscribe([this](const UpdateEvent& event) {
            std::string name(fns::updater::to_string(event.kind));
            if (event.error) {
                name += "/";
                name += std::string(fns::updater::to_string(*event.error));
            }
            kinds_.push_back(name);
            if (event.kind == UpdateEventKind::DownloadProgress) {
                progress.emplace_back(event.received, event.total);
            }
            if (event.kind == UpdateEventKind::Downloaded) {
                package = event.package;
            }
        });
    }

    const std::vector<std::string>& kinds() const { return kinds_; }
    int count_of(const std::string& name) const {
        int count = 0;
        for (const auto& kind : kinds_) {
            if (kind == name) {
                ++count;
            }
        }
        return count;
    }
    int index_of(const std::string& name) const {
        for (std::size_t i = 0; i < kinds_.size(); ++i) {
            if (kinds_[i] == name) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }
    // 反向锚：任何 error 格子（含带错误码的 error/xxx）。
    bool has_error() const {
        for (const auto& name : kinds_) {
            if (name.rfind("error", 0) == 0) {
                return true;
            }
        }
        return false;
    }

    std::vector<std::pair<std::uint64_t, std::uint64_t>> progress;
    std::filesystem::path package;

   private:
    std::shared_ptr<UpdateEventBus::Subscription> handle_;
    std::vector<std::string> kinds_;
};

// 走真实编排入口的 AutoUpdater：Simple 档＋HTTPS 产物地址＋.dmg（非代码载体形态＝包体证据
// 记为 Unsupported 并被放行），故异步面测的是「同一条取包链」，不是绕过信任根的第二套。
inline AutoUpdater make_updater(const std::shared_ptr<FakeClient>& client,
                                const std::filesystem::path& dir) {
    UpdaterOptions options;
    options.feed_url = "https://example.test/feed.json";
    options.product = "demo";
    options.download_dir = dir.string();
    options.state_path = (dir / "state.json").string();
    return AutoUpdater(std::move(options), client);
}

inline AsyncDownloadOptions options_of(std::string_view platform = "macos",
                                       std::string_view arch = "x64",
                                       UpdateEventBus* bus = nullptr) {
    AsyncDownloadOptions options;
    options.platform = platform;
    options.arch = arch;
    options.bus = bus;
    return options;
}

}  // namespace

int main() {
    const std::string pkg = pattern(kPkgLen);

    // ---------- ①等价面：同参异步与同步逐格同值，且根本没退回整块 get ----------
    {
        const auto sync_dir = temp_dir("eq-sync");
        auto sync_client = std::make_shared<FakeClient>();
        sync_client->replies.push_back(full(pkg, 4));
        auto sync_updater = make_updater(sync_client, sync_dir);
        Progress sync_prog;
        const auto sync_got =
            sync_updater.download_update(make_info(kUrl, pkg, kPkgLen), "macos", "x64",
                                         sync_prog.sink());
        CHECK(sync_got.has_value());
        CHECK(sync_client->get_calls == 0);

        const auto async_dir = temp_dir("eq-async");
        auto async_client = std::make_shared<FakeClient>();
        async_client->replies.push_back(full(pkg, 4));
        auto async_updater = make_updater(async_client, async_dir);
        Progress async_prog;
        AsyncDownloadOptions opts;
        opts.platform = "macos";
        opts.arch = "x64";
        opts.on_progress = async_prog.sink();
        auto handle = download_update_async(async_updater, make_info(kUrl, pkg, kPkgLen),
                                            std::move(opts));
        CHECK(handle.valid());
        const auto async_got = handle.get();
        CHECK(async_got.has_value());
        CHECK(handle.done());
        // 同一通道：异步面必须走 get_stream，一次请求、无 Range（全新全量）。
        CHECK(async_client->get_calls == 0);  // 反向锚：不得退回整块 get
        CHECK(async_client->requests.size() == sync_client->requests.size());
        CHECK(async_client->requests.size() == 1);
        CHECK(async_client->requests[0].url == sync_client->requests[0].url);
        CHECK(async_client->requests[0].range.empty());
        // 成品逐格同值：体积、摘要、文件名，以及落盘字节本身。
        CHECK(async_got.has_value() && sync_got.has_value() && async_got->bytes == sync_got->bytes);
        CHECK(async_got.has_value() && sync_got.has_value() &&
              async_got->digest == sync_got->digest);
        CHECK(async_got.has_value() && sync_got.has_value() &&
              async_got->path.filename() == sync_got->path.filename());
        CHECK(read_file(async_dir / "app-1.0.0.dmg") == read_file(sync_dir / "app-1.0.0.dmg"));
        CHECK(read_file(async_dir / "app-1.0.0.dmg") == pkg);
        // 进度序列同形，且终态（received>=total）仍恰好一次——download.h:24 的契约没被封装层改动。
        CHECK(async_prog.events == sync_prog.events);
        CHECK(async_prog.events.size() == 4);
        CHECK(async_prog.terminal(kPkgLen) == 1);
        CHECK(async_prog.monotonic());
        CHECK(partial_count(async_dir) == 0);

        // 结果可重复取（不是只能 get 一次的 future）：二次读取不得再发请求。
        const auto again = handle.get();
        CHECK(again.has_value() && async_got.has_value() && again->digest == async_got->digest);
        CHECK(again.has_value() && again->path == async_got->path);
        CHECK(async_client->requests.size() == 1);
    }

    // ---------- ②取消面：终态＝Cancelled，事件＝update-cancelled 格子，且一字节都不再交付 ----------
    {
        const std::string big = pattern(64);
        const auto dir = temp_dir("cancel");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(big, 4));  // 16 段；第 2 段交付前取消
        // 先把线程停在「请求已发出、尚未交付分块」这一点上，再装取消钩子——
        // 钩子必须在工作线程读它之前写好，否则测的是竞态而不是取消。
        auto gate = std::make_shared<Gate>();
        client->on_request = [gate](std::size_t, const Seen&) { gate->arrive_and_wait(); };
        auto updater = make_updater(client, dir);
        UpdateEventBus bus;
        Recorder recorder(bus);
        auto handle =
            download_update_async(updater, make_info(kUrl, big, big.size()),
                                    options_of("macos", "x64", &bus));
        CHECK(gate->wait_until_entered());
        AsyncDownload* raw = &handle;
        client->on_sink = [raw](std::size_t index) {
            if (index == 1) {
                raw->cancel();
            }
        };
        gate->open();
        const auto got = handle.get();
        CHECK(!got.has_value());
        CHECK(got.has_value() || got.error() == UpdateError::Cancelled);
        // 事件面：只出现 update-cancelled，error 格子一个都不许有（宿主据此退避的判据）。
        CHECK(recorder.count_of("update-cancelled") == 1);
        CHECK(!recorder.has_error());
        CHECK(recorder.index_of("downloaded") == -1);
        // 只交付了取消之前的 1 段；且取消不触发第二轮重试。
        CHECK(client->delivered == 4);
        CHECK(client->requests.size() == 1);
        // 与同步面同构的收尾：前缀保留（下次续传），成品不存在。
        CHECK(partial_count(dir) == 1);
        CHECK(std::filesystem::exists(dir / "app-1.0.0.dmg") == false);
        // 已到终态后再取消＝幂等，不改结果。
        handle.cancel();
        const auto again = handle.get();
        CHECK(!again.has_value());
        CHECK(again.has_value() || again.error() == UpdateError::Cancelled);
        CHECK(recorder.count_of("update-cancelled") == 1);
    }

    // ---------- ③事件面终态：成功＝downloaded＋成品路径；失败＝error／码，且无取消格子 ----------
    {
        const auto dir = temp_dir("event-ok");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg, 4));
        auto updater = make_updater(client, dir);
        UpdateEventBus bus;
        Recorder recorder(bus);
        auto handle =
            download_update_async(updater, make_info(kUrl, pkg, kPkgLen), options_of("macos",
                                                                                      "x64", &bus));
        CHECK(handle.get().has_value());
        CHECK(recorder.count_of("downloaded") == 1);
        CHECK(!recorder.has_error());
        CHECK(recorder.index_of("update-cancelled") == -1);
        CHECK(recorder.package == dir / "app-1.0.0.dmg");
        // 终态进度（received==total）先于 downloaded 落地，且只出现一次。
        CHECK(recorder.progress.size() == 4);
        CHECK(recorder.progress.back() == std::make_pair(static_cast<std::uint64_t>(kPkgLen),
                                                         static_cast<std::uint64_t>(kPkgLen)));
        int terminal_at = -1;
        for (std::size_t i = 0; i < recorder.progress.size(); ++i) {
            if (recorder.progress[i].first >= recorder.progress[i].second) {
                terminal_at = static_cast<int>(i);
            }
        }
        CHECK(terminal_at == 3);
        CHECK(recorder.index_of("download-progress") == 0);
        CHECK(recorder.index_of("downloaded") == 4);  // 四条进度之后才是终态格子
    }
    {
        // platform／arch 原样透传给下载器：清单里只有 x64 时按 arm64 取＝不猜包。
        const auto dir = temp_dir("event-select");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg));
        auto updater = make_updater(client, dir);
        UpdateEventBus bus;
        Recorder recorder(bus);
        auto handle =
            download_update_async(updater, make_info(kUrl, pkg, kPkgLen),
                                    options_of("macos", "arm64", &bus));
        CHECK_ERR(handle.get(), UpdateError::InvalidManifest, "产物选择透传");
        CHECK(client->requests.empty());  // 反向锚：选不出产物时一次网络都不该发
        CHECK(recorder.has_error());
        CHECK(recorder.count_of("update-cancelled") == 0);
    }
    {
        // 失败面也要「与同步逐格同」：盘上残留由下载层决定，本层只保证不改它，故拿同步跑当基准。
        const auto sync_dir = temp_dir("err-sync");
        auto sync_client = std::make_shared<FakeClient>();
        sync_client->replies.push_back(status_only(503));
        auto sync_updater = make_updater(sync_client, sync_dir);
        const auto sync_got =
            sync_updater.download_update(make_info(kUrl, pkg, kPkgLen), "macos", "x64");
        CHECK(!sync_got.has_value());

        const auto dir = temp_dir("event-err");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(status_only(503));
        auto updater = make_updater(client, dir);
        UpdateEventBus bus;
        Recorder recorder(bus);
        auto handle = download_update_async(updater, make_info(kUrl, pkg, kPkgLen),
                                            options_of("macos", "x64", &bus));
        const auto got = handle.get();
        CHECK(!got.has_value());
        CHECK(got.has_value() || got.error() == UpdateError::HttpStatus);
        CHECK(!sync_got.has_value() && !got.has_value() && got.error() == sync_got.error());
        CHECK(client->delivered == sync_client->delivered);
        CHECK(client->requests.size() == sync_client->requests.size());
        CHECK(partial_count(dir) == partial_count(sync_dir));
        CHECK(recorder.has_error());
        CHECK(recorder.count_of("update-cancelled") == 0);
        CHECK(recorder.index_of("downloaded") == -1);
        CHECK(recorder.progress.empty());  // 非 2xx＝零交付
        CHECK(client->delivered == 0);
    }
    {
        // 摘要对不上＝失败终态走 error/hash mismatch，绝不发 downloaded（成品也不在盘上）。
        const auto dir = temp_dir("event-hash");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pattern(kPkgLen, 1)));  // 长度对、内容不对
        auto updater = make_updater(client, dir);
        UpdateEventBus bus;
        Recorder recorder(bus);
        auto handle = download_update_async(updater, make_info(kUrl, pkg, kPkgLen),
                                            options_of("macos", "x64", &bus));
        CHECK_ERR(handle.get(), UpdateError::HashMismatch, "坏包异步终态");
        CHECK(recorder.count_of("downloaded") == 0);
        CHECK(recorder.has_error());
        CHECK(std::filesystem::exists(dir / "app-1.0.0.dmg") == false);
    }

    // ---------- ④生命周期：宿主对象先析构，异步面仍出成品（线程只持下载器副本） ----------
    {
        const auto dir = temp_dir("host-dies");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg, 4));
        auto gate = std::make_shared<Gate>();
        client->on_request = [gate](std::size_t, const Seen&) { gate->arrive_and_wait(); };
        std::unique_ptr<AutoUpdater> updater =
            std::make_unique<AutoUpdater>(make_updater(client, dir));
        auto handle =
            download_update_async(*updater, make_info(kUrl, pkg, kPkgLen), options_of());
        CHECK(gate->wait_until_entered());
        updater.reset();  // 宿主先死：工作线程此刻仍停在闸门前
        gate->open();
        const auto got = handle.get();
        CHECK(got.has_value());
        CHECK(got.has_value() && got->bytes == kPkgLen);
        CHECK(got.has_value() && read_file(got->path) == pkg);
        CHECK(client->requests.size() == 1);
    }

    // ---------- ⑤析构即排空：回调只可能在析构里走完，绝无「宿主清理之后复活」 ----------
    {
        const auto dir = temp_dir("dtor-join");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg, 4));
        auto gate = std::make_shared<Gate>();
        client->on_request = [gate](std::size_t, const Seen&) { gate->arrive_and_wait(); };
        auto hits = std::make_shared<std::atomic<int>>(0);
        {
            auto updater = make_updater(client, dir);
            AsyncDownloadOptions opts;
            opts.platform = "macos";
            opts.arch = "x64";
            opts.on_done = [hits](
                const std::expected<fns::updater::DownloadResult, UpdateError>& result) {
                hits->fetch_add(result.has_value() ? 1 : 2);
            };
            auto handle =
                download_update_async(updater, make_info(kUrl, pkg, kPkgLen), std::move(opts));
            CHECK(gate->wait_until_entered());  // 线程确在飞行中，此后的析构才是「带在途排空」
            CHECK(hits->load() == 0);
            // 句柄在此析构：request_stop + join。闸门从未被打开，故终态只可能是在 join 里跑完的。
        }
        CHECK(hits->load() == 2);  // 取消终态的回调走完了，且只走一次
        CHECK(!gate->opened());
        CHECK(client->requests.size() == 1);
        CHECK(client->delivered == 0);  // 停止位之后一段都没被接收
        CHECK(partial_count(dir) == 1);  // 与同步面同构：留 0 字节前缀，不留成品
        CHECK(std::filesystem::exists(dir / "app-1.0.0.dmg") == false);
    }

    // ---------- ⑥形态面：空句柄不挂死、移动后仍可取结果、取消不碰未发起的句柄 ----------
    {
        AsyncDownload empty;
        CHECK(!empty.valid());
        CHECK(empty.done());
        CHECK_ERR(empty.get(), UpdateError::Cancelled, "空句柄取结果");
        empty.cancel();
        CHECK_ERR(empty.get(), UpdateError::Cancelled, "取消过的空句柄");

        const auto dir = temp_dir("moved");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg));
        auto updater = make_updater(client, dir);
        AsyncDownload first = download_update_async(updater, make_info(kUrl, pkg, kPkgLen),
                                                    options_of());
        // 移动赋值：旧句柄（若还在飞）先被排空，新句柄接手同一次下载。
        first = download_update_async(updater, make_info(kUrl, pkg, kPkgLen), options_of());
        CHECK(first.valid());
        CHECK(first.get().has_value());
        AsyncDownload moved = std::move(first);
        CHECK(moved.valid());
        const auto got = moved.get();
        CHECK(got.has_value());
        CHECK(got.has_value() && got->digest == digest_of(pkg));
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
    }

    cleanup_temp_dirs();
    std::printf("async_download_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
