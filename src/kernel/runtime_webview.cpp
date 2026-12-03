// WebView 韧性：崩溃处理初始化与 WebView 崩溃后的自动重启（从 runtime.cpp 拆出以控制单文件行数）。
#include <filesystem>
#include <string>

#include "fns/kernel/crash.h"
#include "fns/kernel/dev_metrics_panel.h"
#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/version.h"

namespace fns::kernel {

void Runtime::initialize_crash_handling() {
    if (!config_.crash_handler_enabled || config_.crash_app_id.empty() || !platform_) {
        return;
    }
    if (!config_.crash_dump_dir.empty()) {
        last_crash_ = read_last_crash(config_.crash_dump_dir, config_.crash_app_id);
        if (last_crash_) {
            log_warn("crash.recovered",
                     "\"path\":\"" + json_escape(last_crash_->path.string()) + "\"");
            events_.publish("crash.recovered", last_crash_->json);
        }
    }
    const PlatformInfo info = platform_->info();
    const std::string version =
        config_.crash_app_version.empty() ? std::string(kVersionString) : config_.crash_app_version;
    const std::string platform_name = std::string(info.name) + "/" + std::string(info.webview);
    set_crash_context(version, platform_name, config_.window.title);
    if (!install_crash_handler(config_.crash_app_id, config_.crash_dump_dir)) {
        log_warn("crash.handler_install_failed");
    }
}

bool Runtime::restart_webview(std::size_t index) {
    if (index >= windows_.size() || !platform_) {
        return false;
    }
    WindowSlot& slot = windows_[index];
    if (slot.closed || slot.window == nullptr) {
        return false;
    }
    if (slot.restarts >= config_.webview_max_restarts) {
        return false;
    }
    ++slot.restarts;

    // 严格按槽位声明顺序析构，避免遗留回调指向即将销毁的对象。
    slot.metrics_panel.reset();
    slot.ipc.reset();
    slot.webview.reset();

    const bool attached = attach_webview(slot, index, slot.last_url, slot.last_html);
    log_info("webview.restarted", "\"index\":" + std::to_string(static_cast<long long>(index)) +
                                      ",\"attempt\":" + std::to_string(slot.restarts) +
                                      ",\"ok\":" + (attached ? "true" : "false"));
    return attached;
}

unsigned Runtime::webview_restart_count(std::size_t index) const noexcept {
    return index < windows_.size() ? windows_[index].restarts : 0;
}

void Runtime::on_webview_crashed(std::size_t index) {
    if (index >= windows_.size() || !platform_) {
        return;
    }
    const std::string index_text = std::to_string(static_cast<long long>(index));
    events_.publish("webview.crashed", index_text);
    log_warn("webview.crashed", "\"index\":" + index_text);

    if (!config_.webview_auto_restart) {
        return;
    }
    if (windows_[index].restarts >= config_.webview_max_restarts) {
        log_warn("webview.restart_exhausted", "\"index\":" + index_text);
        return;
    }

    // 重建投递到平台主线程，避免在 WebView 自身的事件回调栈内销毁后端对象。
    platform_->post([this, index] {
        if (index < windows_.size()) {
            (void)restart_webview(index);
        }
    });
}

}  // namespace fns::kernel
