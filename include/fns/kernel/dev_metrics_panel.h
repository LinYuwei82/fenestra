#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace fns::kernel {

class Platform;
class WebView;

// 开发态指标面板：周期性把 Metrics::snapshot_json() 注入页面右上角浮层。
// 生命周期必须短于所属 WebView；析构时会先停线程再解除目标引用。
class DevMetricsPanel {
   public:
    DevMetricsPanel(Platform& platform, WebView& webview, unsigned interval_ms = 1000);
    ~DevMetricsPanel();

    DevMetricsPanel(const DevMetricsPanel&) = delete;
    DevMetricsPanel& operator=(const DevMetricsPanel&) = delete;

    void stop();

    // 面板引导脚本：创建浮层并注册 window.__fnsMetrics。
    static std::string_view bootstrap_script() noexcept;
    // 把指标 JSON 推给页面；面板尚未创建时静默忽略。
    static std::string update_script(std::string_view metrics_json);

   private:
    void run();
    void post_script(std::string script);

    Platform& platform_;
    std::shared_ptr<std::atomic<WebView*>> target_;
    unsigned interval_ms_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stopping_ = false;
    std::thread thread_;
};

}  // namespace fns::kernel
