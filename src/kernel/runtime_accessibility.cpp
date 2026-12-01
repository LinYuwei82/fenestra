#include <memory>
#include <string>

#include "fns/kernel/accessibility.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/system.h"

namespace fns::kernel {

void Runtime::start_accessibility_watching() {
    if (!config_.forward_accessibility_preferences || !platform_) {
        return;
    }
    accessibility_ = platform_->accessibility_preferences();
    if (!platform_->accessibility_support().system_preferences) {
        return;
    }
    // 轮询只关心无障碍字段；dark_theme/locale 使用默认值，避免与主题变化重复回调。
    accessibility_watcher_ = std::make_unique<SystemWatcher>(
        [this](const SystemSnapshot&) {
            if (platform_) {
                platform_->post([this] { refresh_accessibility(); });
            }
        },
        1000,
        [this] {
            SystemSnapshot snapshot;
            if (platform_) {
                snapshot.accessibility = platform_->accessibility_preferences();
            }
            return snapshot;
        });
}

void Runtime::stop_accessibility_watching() {
    if (accessibility_watcher_) {
        accessibility_watcher_->stop();
        accessibility_watcher_.reset();
    }
}

AccessibilitySupport Runtime::accessibility_support() const noexcept {
    return platform_ ? platform_->accessibility_support() : AccessibilitySupport{};
}

AccessibilityPreferences Runtime::accessibility_preferences() const noexcept {
    return accessibility_;
}

void Runtime::push_accessibility(WindowSlot& slot) {
    if (!config_.forward_accessibility_preferences || !slot.webview) {
        return;
    }
    slot.webview->eval(accessibility_bootstrap_script(accessibility_, slot.accessibility.name,
                                                      slot.accessibility.role));
}

Status Runtime::apply_accessibility(const AccessibilityOptions& options, std::size_t index) {
    if (index >= windows_.size() || !windows_[index].window) {
        return Status::InvalidArgument;
    }
    WindowSlot& slot = windows_[index];
    Status result = Status::Ok;
    const auto merge = [&result](Status status) {
        if (status != Status::Ok) {
            result = status;
        }
    };

    if (!options.name.empty()) {
        merge(slot.window->set_accessible_name(options.name));
        slot.accessibility.name = options.name;
    }
    merge(slot.window->set_accessible_role(options.role));
    slot.accessibility.role = options.role;

    if (slot.webview) {
        if (!options.webview_name.empty()) {
            merge(slot.webview->set_accessible_name(options.webview_name));
            slot.accessibility.webview_name = options.webview_name;
        }
        merge(slot.webview->set_tab_cycle(options.tab_cycle));
        slot.accessibility.tab_cycle = options.tab_cycle;
    }

    push_accessibility(slot);
    return result;
}

bool Runtime::focus_webview(std::size_t index) {
    if (index >= windows_.size() || !windows_[index].webview) {
        return false;
    }
    return windows_[index].webview->focus_webview() == Status::Ok;
}

void Runtime::refresh_accessibility() {
    if (!platform_) {
        return;
    }
    accessibility_ = platform_->accessibility_preferences();
    events_.publish("accessibility.changed", accessibility_preferences_json(accessibility_));
    for (auto& slot : windows_) {
        push_accessibility(slot);
    }
}

}  // namespace fns::kernel
