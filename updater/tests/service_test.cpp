// WP-5 调度/事件用例：tick 的阶段事件序列、Q2 默认档（不自动下载／不轮询）、
// 单飞（并发调用共用一次网络检查）、退避档位与错误抑制。
// 安装策略分派另置 service_policy_test.cpp（守 500 行闸门，桩共用 service_test_support.h）。
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/service.h"
#include "fns/updater/updater.h"
#include "service_test_support.h"
#include "updater_test_support.h"

int g_failures = 0;

namespace fs = std::filesystem;
using namespace fns_updater_test;
using namespace fns_service_test;
using fns::updater::AutoUpdater;
using fns::updater::ServiceOptions;
using fns::updater::UpdateError;
using fns::updater::UpdateInfo;
using fns::updater::UpdaterService;

int main() {
    // ---------- tick 的阶段事件：默认档不自动下载 ----------
    {
        Scratch scratch("fns-service-tick");
        auto options = scratch.options();
        auto client = std::make_shared<FakeClient>(scratch.payload);
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{});
        Recorder recorder(service.events());

        auto ticked = service.tick();
        CHECK(ticked.has_value());
        CHECK(ticked && ticked->has_value());
        CHECK(ticked && *ticked && (*ticked)->version == k_target);
        const std::vector<std::string> want{"checking", "available"};
        CHECK(recorder.kinds() == want);
        CHECK(client->requests == 1);  // Q2 反向锚：auto_download=false ⇒ 没有取包请求
        CHECK(service.consecutive_failures() == 0);

        // 同版本幂等重取仍返回该条（游标防重放不等于「第二次静默」）。
        recorder.clear();
        auto again = service.tick();
        CHECK(again.has_value());
        const std::vector<std::string> repeat{"checking", "available"};
        CHECK(recorder.kinds() == repeat);
    }

    // ---------- 没有新版本 ----------
    {
        Scratch scratch("fns-service-uptodate");
        auto options = scratch.options();
        options.current_version = k_target;  // 持平＝无更新（回退另有一档，见下）
        auto client = std::make_shared<FakeClient>(scratch.payload);
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{});
        Recorder recorder(service.events());
        auto ticked = service.tick();
        CHECK(ticked.has_value());
        CHECK(ticked && !ticked->has_value());
        const std::vector<std::string> want{"checking", "up-to-date"};
        CHECK(recorder.kinds() == want);
    }

    // ---------- 服务端版本更旧：判错误而非「无更新」 ----------
    // 「持平」与「回退」在信任根上是两回事：后者可能是重放或配置错位，静默当成没更新会藏住它。
    {
        Scratch scratch("fns-service-downgrade");
        auto options = scratch.options();
        const Version newer{9, 9, 9};
        options.current_version = newer;
        auto client = std::make_shared<FakeClient>(scratch.payload);
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{});
        Recorder recorder(service.events());
        auto ticked = service.tick();
        CHECK_ERR(ticked, UpdateError::DowngradeRejected, "回退判错误");
        const std::vector<std::string> want{"checking", "error/downgrade rejected"};
        CHECK(recorder.kinds() == want);
        CHECK(service.consecutive_failures() == 1);
    }

    // ---------- 信任根失败照样走事件流，且不推进游标 ----------
    {
        Scratch scratch("fns-service-error");
        auto options = scratch.options();
        auto client = std::make_shared<FakeClient>(tampered(scratch.payload, "tampered"));
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{});
        Recorder recorder(service.events());
        auto ticked = service.tick();
        CHECK(!ticked);
        CHECK(recorder.kinds().size() == 2);
        const bool error_event = recorder.kinds()[1].rfind("error/", 0) == 0;
        CHECK(error_event);
        CHECK(service.consecutive_failures() == 1);

        // 同一错误码连续重复＝只报一次（轮询面防刷屏），但失败计数继续累加。
        auto again = service.tick();
        CHECK(!again);
        CHECK(recorder.kinds().size() == 3);  // 反向锚：抑制失效时此处为 4
        CHECK(service.consecutive_failures() == 2);
        service.reset_failures();
        CHECK(service.consecutive_failures() == 0);
    }

    // ---------- 关闭抑制后逐次上报 ----------
    {
        Scratch scratch("fns-service-nosuppress");
        auto options = scratch.options();
        auto client = std::make_shared<FakeClient>(tampered(scratch.payload, "tampered"));
        ServiceOptions service_options;
        service_options.suppress_repeat_errors = false;
        UpdaterService service(AutoUpdater(options, client), service_options);
        Recorder recorder(service.events());
        (void)service.tick();
        (void)service.tick();
        CHECK(recorder.kinds().size() == 4);
    }

    // ---------- 自动下载档：请求走到下载阶段并以其错误收尾 ----------
    {
        Scratch scratch("fns-service-autodl");
        auto options = scratch.options();
        options.auto_download = true;
        // 清单里的产物 URL 仍指向 feed 地址内容：Fake 返回信封 JSON，摘要必然不符。
        auto client = std::make_shared<FakeClient>(scratch.payload);
        ServiceOptions service_options;
        service_options.platform = "windows";
        service_options.arch = "x64";
        UpdaterService service(AutoUpdater(options, client), service_options);
        Recorder recorder(service.events());
        auto ticked = service.tick();
        CHECK(!ticked);  // 下载失败＝本轮失败，不返回「已就绪」的假成功
        CHECK(client->requests == 2);
        CHECK(recorder.kinds().size() >= 3);
        CHECK(recorder.kinds()[0] == "checking");
        CHECK(recorder.kinds()[1] == "available");
        CHECK(recorder.kinds().back().rfind("error/", 0) == 0);
    }

    // ---------- 单飞：并发 tick 只发一次网络检查 ----------
    {
        Scratch scratch("fns-service-flight");
        auto options = scratch.options();
        auto client = std::make_shared<BlockingClient>(scratch.payload);
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{});
        Recorder recorder(service.events());

        std::expected<std::optional<UpdateInfo>, UpdateError> first{std::optional<UpdateInfo>{}};
        std::expected<std::optional<UpdateInfo>, UpdateError> second{std::optional<UpdateInfo>{}};
        std::thread a([&] { first = service.tick(); });
        client->wait_requests(1);
        CHECK(service.check_in_flight());
        std::thread b([&] { second = service.tick(); });
        // 给 b 进入等待窗口：a 仍被客户端挡着，不可能在此期间落账，故不存在竞态判式。
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        client->release();
        a.join();
        b.join();
        CHECK(client->requests() == 1);   // 反向锚：单飞失效＝feed 被打两次
        CHECK(recorder.checking() == 1);  // 后来者复用结果，不再发 Checking 事件
        CHECK(!service.check_in_flight());
        CHECK(first.has_value());
        CHECK(second.has_value());
        CHECK(first && second && first->has_value() && second->has_value() &&
              (*first)->version == (*second)->version);
    }

    // ---------- 轮询开关与退避档 ----------
    {
        Scratch scratch("fns-service-poll");
        auto options = scratch.options();  // Q2 默认：poll_interval=0
        auto client = std::make_shared<FakeClient>(scratch.payload);
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{});
        CHECK(!service.start());
        CHECK(!service.running());
        CHECK(client->requests == 0);  // 反向锚：默认档不起线程

        options.poll_interval = std::chrono::seconds(1);
        auto ticker_client = std::make_shared<FakeClient>(scratch.payload);
        UpdaterService ticker(AutoUpdater(options, ticker_client), ServiceOptions{});
        CHECK(ticker.start());
        CHECK(ticker.running());
        // 有界等待第一次轮询落账，而不是 sleep 满一个周期后猜。
        int waits = 0;
        while (ticker_client->requests == 0 && waits < 300) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            ++waits;
        }
        CHECK(ticker_client->requests >= 1);
        ticker.stop();
        CHECK(!ticker.running());

        // 退避：0＝周期档；之后按 base<<（n-1）叠加不超过 1/8 的抖动，封顶 max_backoff。
        ServiceOptions backoff_options;
        backoff_options.retry_backoff_base = std::chrono::seconds(60);
        backoff_options.max_backoff = std::chrono::seconds(3600);
        backoff_options.jitter_seed = 42;
        UpdaterService backoff(AutoUpdater(options, std::make_shared<FakeClient>("{}")),
                               backoff_options);
        CHECK(backoff.next_delay(0) == std::chrono::seconds(1));  // poll_interval 档
        for (std::size_t n = 1; n <= 12; ++n) {
            const auto delay = backoff.next_delay(n);
            const std::uint64_t tier = std::min<std::uint64_t>(60ULL << std::min<std::size_t>(n - 1, 16),
                                                               3600ULL);
            CHECK(delay.count() >= static_cast<long long>(tier));
            CHECK(delay.count() <= static_cast<long long>(tier + tier / 8));
            CHECK(delay.count() <= 3600);
            CHECK(backoff.next_delay(n) == delay);  // 确定性：同输入同档位
        }
        CHECK(backoff.next_delay(40).count() == 3600);  // 封顶后不再膨胀
    }

    std::printf("service_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
