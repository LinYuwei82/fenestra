// v2 配置默认档回归：把首轮的两条裁决（Q1 安装时机默认 DeferredAtStartup、
// Q2 轮询与自动下载默认关）钉成断言——默认值被随手翻开会先红在这里，
// 而不是等到真机「应用突然自动重启」才发现。
#include <chrono>
#include <cstdio>

#include "fns/updater/config.h"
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

using fns::updater::AutoUpdater;
using fns::updater::InstallPolicy;
using fns::updater::ReleaseChannel;
using fns::updater::UpdaterOptions;

}  // namespace

int main() {
    const UpdaterOptions defaults;

    // 1) Q2：首轮高副作用行为一律关闭。
    CHECK(defaults.auto_download == false);
    CHECK(defaults.poll_interval == std::chrono::seconds{0});
    CHECK(defaults.channel == ReleaseChannel::Stable);

    // 2) Q1：安装时机默认「下次启动补装」，三平台均可兑现。
    CHECK(defaults.install_policy == InstallPolicy::DeferredAtStartup);

    // 3) 未显式给当前版本时不臆造版本比较依据。
    CHECK(!defaults.current_version.has_value());
    CHECK(defaults.feed_url.empty());

    // 4) 中间件与游标落盘位置有非空默认值。
    CHECK(defaults.download_dir == "updates");
    CHECK(defaults.state_path == "updates/state.json");

    // 5) 骨架可构造且配置原样可读（WP-3 接 check_for_updates 时不改本构造签名语义）。
    UpdaterOptions options;
    options.feed_url = "https://example.test/latest.fns.json";
    options.channel = ReleaseChannel::Beta;
    options.current_version = fns::updater::Version{1, 4, 1};
    options.poll_interval = std::chrono::hours{24};
    options.auto_download = true;
    options.install_policy = InstallPolicy::RelaunchNow;

    const AutoUpdater updater(options);
    CHECK(updater.options().feed_url == options.feed_url);
    CHECK(updater.options().channel == ReleaseChannel::Beta);
    CHECK(updater.options().current_version == options.current_version);
    CHECK(updater.options().poll_interval == std::chrono::hours{24});
    CHECK(updater.options().auto_download == true);
    CHECK(updater.options().install_policy == InstallPolicy::RelaunchNow);

    std::printf("options_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
