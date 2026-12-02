// 拖放路径回调：注册语义与 Runtime → WebView 转发。
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "capability_test_util.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

void check_null_platform() {
    const auto platform = fns::kernel::make_null_platform();
    auto window = platform->create_window({});
    CHECK(window.has_value());
    auto webview = platform->create_webview(**window);
    CHECK(webview.has_value());
    CHECK((*webview)->set_file_drop_handler([](std::vector<std::string>) {}) ==
          fns::kernel::Status::NotSupported);
}

void check_runtime_forwarding() {
    auto platform = std::make_unique<fns_test::RecordingPlatform>();
    auto* raw = platform.get();
    fns::kernel::RuntimeConfig config;
    config.start_url = "about:blank";
    config.crash_handler_enabled = false;
    fns::kernel::Runtime runtime(std::move(config), std::move(platform));
    CHECK(runtime.initialize());

    std::vector<std::string> received;
    CHECK(runtime.set_file_drop_handler([&received](std::vector<std::string> paths) {
        received = std::move(paths);
    }) == fns::kernel::Status::Ok);
    CHECK(raw->webview != nullptr);
    CHECK(raw->webview->drop_callback != nullptr);

    raw->webview->drop_callback({"/tmp/a.txt", "/tmp/b.txt"});
    CHECK(received.size() == 2);
    CHECK(received.size() == 2 && received[0] == "/tmp/a.txt");
    CHECK(received.size() == 2 && received[1] == "/tmp/b.txt");

    CHECK(runtime.set_file_drop_handler([](std::vector<std::string>) {}, 9) ==
          fns::kernel::Status::InvalidArgument);

    // 后端无法提供真实路径时必须如实返回 NotSupported。
    raw->webview->drop_supported = false;
    CHECK(runtime.set_file_drop_handler([](std::vector<std::string>) {}) ==
          fns::kernel::Status::NotSupported);
}

}  // namespace

int main() {
    check_null_platform();
    check_runtime_forwarding();

    if (g_failures != 0) {
        std::fprintf(stderr, "file_drop_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("file_drop_test: ALL PASS\n");
    return 0;
}
