// 开发态指标面板：脚本生成与周期性注入（使用无头平台，无系统副作用）。
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/dev_metrics_panel.h"
#include "fns/kernel/metrics.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/webview.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// 记录 eval 文本的假 WebView。
class FakeWebView final : public fns::kernel::WebView {
   public:
    bool load_url(std::string_view) override { return true; }
    bool load_html(std::string_view) override { return true; }
    void eval(std::string_view script) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        scripts_.emplace_back(script);
        wake_.notify_all();
    }
    void resize(int, int) override {}
    void on_navigation_completed(fns::kernel::NavigationCallback) override {}
    void on_message(fns::kernel::MessageCallback) override {}
    void post_text(std::string_view) override {}
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    bool wait_for_scripts(std::size_t count, int timeout_ms) {
        std::unique_lock<std::mutex> lock(mutex_);
        return wake_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                              [this, count] { return scripts_.size() >= count; });
    }

    std::string last_script() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return scripts_.empty() ? std::string{} : scripts_.back();
    }

    std::size_t count() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return scripts_.size();
    }

   private:
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::vector<std::string> scripts_;
};

void check_scripts() {
    const std::string_view bootstrap = fns::kernel::DevMetricsPanel::bootstrap_script();
    CHECK(bootstrap.find("fns-metrics") != std::string_view::npos);
    CHECK(bootstrap.find("__fnsMetrics") != std::string_view::npos);

    const std::string update =
        fns::kernel::DevMetricsPanel::update_script("{\"counters\":{},\"gauges\":{}}");
    CHECK(update.find("__fnsMetrics") != std::string::npos);
    CHECK(update.find("\"counters\"") != std::string::npos);
}

void check_injection() {
    auto platform = fns::kernel::make_null_platform();
    FakeWebView view;
    fns::kernel::metrics().increment("panel.test");

    {
        fns::kernel::DevMetricsPanel panel(*platform, view, 10);
        CHECK(view.wait_for_scripts(2, 2000));
        CHECK(view.last_script().find("panel.test") != std::string::npos);
    }

    const std::size_t after_stop = view.count();
    const bool grew = view.wait_for_scripts(after_stop + 1, 100);
    CHECK(!grew);
}

}  // namespace

int main() {
    check_scripts();
    check_injection();

    if (g_failures != 0) {
        std::fprintf(stderr, "dev_metrics_panel_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("dev_metrics_panel_test: ALL PASS\n");
    return 0;
}
