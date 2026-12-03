#include "fns/kernel/dev_metrics_panel.h"

#include <chrono>
#include <mutex>
#include <string>
#include <utility>

#include "fns/kernel/metrics.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/webview.h"

namespace fns::kernel {
namespace {

// 固定右上角浮层；textContent 更新避免注入 HTML 带来的转义问题。
constexpr std::string_view kBootstrapScript = R"JS((function () {
  if (window.__fnsMetrics) { return; }
  var box = document.createElement('div');
  box.id = 'fns-metrics';
  box.style.cssText = 'position:fixed;top:8px;right:8px;z-index:2147483647;' +
      'background:rgba(20,20,20,.82);color:#e6e6e6;font:12px/1.5 monospace;' +
      'padding:8px 10px;border-radius:6px;white-space:pre;pointer-events:none';
  document.documentElement.appendChild(box);
  window.__fnsMetrics = function (data) {
    var out = [];
    ['counters', 'gauges'].forEach(function (group) {
      var items = (data && data[group]) || {};
      var keys = Object.keys(items).sort();
      if (!keys.length) { return; }
      out.push('[' + group + ']');
      keys.forEach(function (key) { out.push(key + ': ' + items[key]); });
    });
    box.textContent = out.join('\n') || '(no metrics)';
  };
})();)JS";

}  // namespace

std::string_view DevMetricsPanel::bootstrap_script() noexcept { return kBootstrapScript; }

std::string DevMetricsPanel::update_script(std::string_view metrics_json) {
    std::string script = "if (window.__fnsMetrics) { window.__fnsMetrics(";
    script.append(metrics_json);
    script.append("); }");
    return script;
}

DevMetricsPanel::DevMetricsPanel(Platform& platform, WebView& webview, unsigned interval_ms)
    : platform_(platform),
      target_(std::make_shared<std::atomic<WebView*>>(&webview)),
      interval_ms_(interval_ms == 0 ? 1000 : interval_ms) {
    thread_ = std::thread([this] { run(); });
}

DevMetricsPanel::~DevMetricsPanel() { stop(); }

void DevMetricsPanel::stop() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        stopping_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
    // 线程结束后解除引用，避免排队中的任务访问已销毁的 WebView。
    target_->store(nullptr);
}

void DevMetricsPanel::run() {
    post_script(std::string(bootstrap_script()));
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
        if (wake_.wait_for(lock, std::chrono::milliseconds(interval_ms_),
                           [this] { return stopping_; })) {
            break;
        }
        lock.unlock();
        // 每轮重建：页面导航会清空 DOM，引导脚本幂等可安全重复执行。
        post_script(std::string(bootstrap_script()) + update_script(metrics().snapshot_json()));
        lock.lock();
    }
}

void DevMetricsPanel::post_script(std::string script) {
    auto target = target_;
    platform_.post([target, script = std::move(script)] {
        if (WebView* view = target->load(); view != nullptr) {
            view->eval(script);
        }
    });
}

}  // namespace fns::kernel
