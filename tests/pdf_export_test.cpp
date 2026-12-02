// PDF 落盘：不回退到打印对话框，Runtime 转发路径并回传完成状态。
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
    CHECK(!(*webview)->export_pdf(
        "/tmp/out.pdf", [&called](const fns::kernel::PdfExportResult&) { called = true; }));
    CHECK(!called);
}

void check_runtime_forwarding() {
    auto platform = std::make_unique<fns_test::RecordingPlatform>();
    auto* raw = platform.get();
    fns::kernel::RuntimeConfig config;
    config.start_url = "about:blank";
    config.crash_handler_enabled = false;
    fns::kernel::Runtime runtime(std::move(config), std::move(platform));
    CHECK(runtime.initialize());

    fns::kernel::PdfExportResult observed;
    bool called = false;
    CHECK(runtime.export_pdf("/tmp/report.pdf", [&](const fns::kernel::PdfExportResult& result) {
        observed = result;
        called = true;
    }));
    CHECK(raw->webview != nullptr);
    CHECK(raw->webview->pdf_path == "/tmp/report.pdf");
    CHECK(raw->webview->pdf_callback != nullptr);

    fns::kernel::PdfExportResult reply;
    reply.ok = true;
    raw->webview->pdf_callback(reply);
    CHECK(called);
    CHECK(observed.ok);

    CHECK(!runtime.export_pdf("/tmp/x.pdf", {}, 9));

    raw->webview->pdf_supported = false;
    CHECK(!runtime.export_pdf("/tmp/x.pdf", {}));
}

}  // namespace

int main() {
    check_null_platform();
    check_runtime_forwarding();

    if (g_failures != 0) {
        std::fprintf(stderr, "pdf_export_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("pdf_export_test: ALL PASS\n");
    return 0;
}
