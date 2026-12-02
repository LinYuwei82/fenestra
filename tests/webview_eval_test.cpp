// 带返回值的 eval：null 平台如实不支持，Runtime 转发并回传 JSON 结果。
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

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
    bool called = false;
    CHECK(!(*webview)->eval_with_result(
        "1 + 1", [&called](const fns::kernel::EvalResult&) { called = true; }));
    CHECK(!called);
    CHECK((*webview)->perform_standard_edit(fns::kernel::StandardEditCommand::Copy) ==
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

    fns::kernel::EvalResult observed;
    bool called = false;
    CHECK(runtime.eval_script("Promise.resolve(21 * 2)", [&](const fns::kernel::EvalResult& value) {
        observed = value;
        called = true;
    }));
    CHECK(raw->webview != nullptr);
    CHECK(raw->webview->eval_script == "Promise.resolve(21 * 2)");
    CHECK(raw->webview->eval_callback != nullptr);

    fns::kernel::EvalResult reply;
    reply.ok = true;
    reply.value = "42";
    raw->webview->eval_callback(reply);
    CHECK(called);
    CHECK(observed.ok);
    CHECK(observed.value == "42");

    CHECK(!runtime.eval_script("1", [](const fns::kernel::EvalResult&) {}, 9));

    // 后端返回不支持时，Runtime 原样返回 false。
    raw->webview->eval_supported = false;
    CHECK(!runtime.eval_script("1", [](const fns::kernel::EvalResult&) {}));
}

}  // namespace

int main() {
    check_null_platform();
    check_runtime_forwarding();

    if (g_failures != 0) {
        std::fprintf(stderr, "webview_eval_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("webview_eval_test: ALL PASS\n");
    return 0;
}
