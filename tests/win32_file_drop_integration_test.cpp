// Windows 拖放集成测试：真实 WebView2 + 合成 CF_HDROP，验证页面 JSON 消息和 C++ 回调。
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace {

constexpr char kDropPath[] = "C:\\temp\\fns-drop-test.txt";

class DropIntegrationTest {
   public:
    bool run() {
        fns::kernel::RuntimeConfig config;
        config.start_html =
            "<!doctype html><html><head><meta charset=\"utf-8\"></head><body>drop</body></html>";
        config.window.title = "fenestra drop integration";
        config.crash_handler_enabled = false;

        runtime_ = std::make_unique<fns::kernel::Runtime>(std::move(config),
                                                          fns::kernel::make_win32_platform());
        if (!runtime_->initialize()) {
            return fail("initialize");
        }
        fns::kernel::WebView* view = runtime_->webview();
        if (view == nullptr) {
            return fail("webview");
        }
        view->on_navigation_completed([this, view](bool ok) { on_navigation(view, ok); });
        const int exit_code = runtime_->run();
        if (exit_code != 0) {
            std::fprintf(stderr, "drop integration: platform exit %d\n", exit_code);
            success_ = false;
        }
        return success_;
    }

   private:
    void on_navigation(fns::kernel::WebView* view, bool ok) {
        if (finished_ || started_) {
            return;
        }
        started_ = true;
        if (!ok) {
            fail("navigation");
            return;
        }
        view->eval(
            "window.__fnsDrop = null;"
            "window.chrome.webview.addEventListener('message', function (e) {"
            "  window.__fnsDrop = e.data;"
            "});");
        view->eval_with_result(
            "!!(window.chrome && window.chrome.webview)",
            [this, view](const fns::kernel::EvalResult& result) {
                if (!result.ok || result.value != "true") {
                    fail("webview bridge unavailable");
                    return;
                }
                const fns::kernel::Status status =
                    runtime_->set_file_drop_handler([this](std::vector<std::string> paths) {
                        callback_ok_ = paths.size() == 1 && paths[0] == kDropPath;
                    });
                if (status != fns::kernel::Status::Ok) {
                    fail("set_file_drop_handler");
                    return;
                }
                if (!runtime_->platform().simulate_file_drop(*view, {kDropPath})) {
                    fail("simulate_file_drop");
                    return;
                }
                poll(view, 0);
            });
    }

    void poll(fns::kernel::WebView* view, int attempt) {
        if (attempt >= 100) {
            fail("page message timeout");
            return;
        }
        view->eval_with_result(
            "window.__fnsDrop === null ? null : JSON.stringify(window.__fnsDrop)",
            [this, view, attempt](const fns::kernel::EvalResult& result) {
                if (result.ok && result.value != "null") {
                    const bool has_type = result.value.find("file_drop") != std::string::npos;
                    const bool has_path =
                        result.value.find("fns-drop-test.txt") != std::string::npos;
                    if (!has_type || !has_path) {
                        fail("unexpected page message: " + result.value);
                        return;
                    }
                    if (!callback_ok_) {
                        fail("C++ callback did not receive the path");
                        return;
                    }
                    success_ = true;
                    finish();
                    return;
                }
                runtime_->platform().post([this, view, attempt] { poll(view, attempt + 1); });
            });
    }

    bool fail(std::string_view reason) {
        std::fprintf(stderr, "drop integration: %s\n", std::string(reason).c_str());
        success_ = false;
        finish();
        return false;
    }

    void finish() {
        if (finished_) {
            return;
        }
        finished_ = true;
        runtime_->quit();
    }

    std::unique_ptr<fns::kernel::Runtime> runtime_;
    bool callback_ok_ = false;
    bool success_ = false;
    bool finished_ = false;
    bool started_ = false;
};

}  // namespace

int main() {
    DropIntegrationTest test;
    if (!test.run()) {
        std::fprintf(stderr, "win32_file_drop_integration_test: FAILED\n");
        return 1;
    }
    std::printf("win32_file_drop_integration_test: ALL PASS\n");
    return 0;
}
