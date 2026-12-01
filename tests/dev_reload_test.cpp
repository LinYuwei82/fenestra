// 开发态热更新：指纹稳定性、内容变化检测与轮询回调。
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

#include "fns/kernel/dev_reload.h"

namespace {

namespace fs = std::filesystem;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

void write_file(const fs::path& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

}  // namespace

int main() {
    using fns::kernel::DevReloader;
    using fns::kernel::dev_asset_fingerprint;

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root =
        fs::temp_directory_path() / ("fns-dev-reload-" + std::to_string(stamp));
    std::error_code ec;
    fs::create_directories(root, ec);
    CHECK(!ec);

    // 目录不存在时指纹固定不变。
    CHECK(dev_asset_fingerprint(root / "missing") == dev_asset_fingerprint(root / "missing"));

    write_file(root / "index.html", "v1");
    const auto first = dev_asset_fingerprint(root);
    CHECK(first == dev_asset_fingerprint(root));

    // 内容变化（长度不同）必须改变指纹。
    write_file(root / "index.html", "v2-longer");
    CHECK(dev_asset_fingerprint(root) != first);

    // 新增文件同样改变指纹。
    const auto after_edit = dev_asset_fingerprint(root);
    write_file(root / "app.js", "console.log(1)");
    CHECK(dev_asset_fingerprint(root) != after_edit);

    // 轮询回调：等待线程完成首次取样后再改动文件，回调应在超时前触发。
    std::mutex mutex;
    std::condition_variable cv;
    bool fired = false;
    DevReloader reloader(
        root,
        [&] {
            const std::lock_guard<std::mutex> lock(mutex);
            fired = true;
            cv.notify_all();
        },
        30);

    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    write_file(root / "app.css", "body{margin:0}");

    {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(cv.wait_for(lock, std::chrono::seconds(5), [&] { return fired; }));
    }

    reloader.stop();
    fs::remove_all(root, ec);

    std::printf("dev_reload_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
