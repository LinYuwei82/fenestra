// 系统集成：平台信息、深链接解析与主题/语言变化轮询。
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>

#include "fns/kernel/system.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

}  // namespace

int main() {
    using fns::kernel::parse_deep_link;
    using fns::kernel::platform_name;
    using fns::kernel::system_snapshot;
    using fns::kernel::SystemSnapshot;
    using fns::kernel::SystemWatcher;

    CHECK(!platform_name().empty());
    const auto snapshot = system_snapshot();
    CHECK(!snapshot.locale.empty());

    const auto link = parse_deep_link("fenestra://open/file?path=a%20b&x=1", "fenestra");
    CHECK(link.has_value());
    if (link) {
        CHECK(link->action == "open");
        CHECK(link->params.at("path") == "a b");
        CHECK(link->params.at("x") == "1");
    }

    // 协议大小写不敏感，action 原样保留。
    const auto upper = parse_deep_link("FENESTRA://Open?q=hello+world", "fenestra");
    CHECK(upper.has_value());
    CHECK(upper.has_value() && upper->action == "Open");
    CHECK(upper.has_value() && upper->params.at("q") == "hello world");

    // 协议不匹配、缺少 action、空 scheme 均拒绝。
    CHECK(!parse_deep_link("other://open", "fenestra").has_value());
    CHECK(!parse_deep_link("fenestra://?x=1", "fenestra").has_value());
    CHECK(!parse_deep_link("fenestra://open", "").has_value());

    // 命令行提取：跳过普通参数，命中 URL；整体引号包裹同样识别。
    const auto from_args = fns::kernel::deep_link_from_arguments(
        {"app.exe", "fenestra://open/file?x=1", "--flag"}, "fenestra");
    CHECK(from_args.has_value());
    CHECK(from_args.has_value() && *from_args == "fenestra://open/file?x=1");
    const auto quoted =
        fns::kernel::deep_link_from_arguments({"app.exe", "\"fenestra://open?q=1\""}, "fenestra");
    CHECK(quoted.has_value());
    CHECK(quoted.has_value() && *quoted == "fenestra://open?q=1");
    CHECK(!fns::kernel::deep_link_from_arguments({"app.exe", "--flag"}, "fenestra").has_value());
    CHECK(!fns::kernel::deep_link_from_arguments({"other://open"}, "fenestra").has_value());
    CHECK(!fns::kernel::deep_link_from_arguments({"fenestra://open"}, "").has_value());

    // 轮询回调：假采样器在第 3 次返回深色主题后应触发一次。
    std::mutex mutex;
    std::condition_variable cv;
    bool fired = false;
    bool seen_dark = false;
    int calls = 0;
    SystemWatcher watcher(
        [&](const SystemSnapshot& current) {
            const std::lock_guard<std::mutex> lock(mutex);
            fired = true;
            seen_dark = current.dark_theme;
            cv.notify_all();
        },
        30,
        [&calls] {
            ++calls;
            SystemSnapshot snapshot;
            snapshot.dark_theme = calls > 2;
            snapshot.locale = "en";
            return snapshot;
        });

    {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(cv.wait_for(lock, std::chrono::seconds(5), [&] { return fired; }));
    }
    CHECK(seen_dark);
    watcher.stop();

    // 显示器枚举：Windows/macOS 至少一个主屏；Linux 有 X 连接时返回有效
    // 几何，无头或纯 Wayland（无 Xwayland）允许为空。
    const auto monitors = fns::kernel::list_monitors();
#if defined(_WIN32) || defined(__APPLE__)
    CHECK(!monitors.empty());
    if (!monitors.empty()) {
        CHECK(monitors.front().primary);
        for (const auto& monitor : monitors) {
            CHECK(monitor.width > 0);
            CHECK(monitor.height > 0);
        }
    }
#elif defined(__linux__)
    for (const auto& monitor : monitors) {
        CHECK(monitor.width > 0);
        CHECK(monitor.height > 0);
    }
#else
    CHECK(monitors.empty());
#endif

    std::printf("system_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
