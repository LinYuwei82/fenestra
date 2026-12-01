#pragma once

#include <string>
#include <string_view>

#include "fns/kernel/accessibility.h"
#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"

namespace fns::kernel::detail {

// WebView 后端共用的无障碍桥：可访问名称与 Tab 焦点循环通过页面脚本落地，
// 具体后端只需实现原生焦点转移，并在导航完成后调用 reapply_accessibility。
class WebViewAccessibilityBase : public WebView {
   public:
    Status set_accessible_name(std::string_view name) override {
        accessible_name_ = std::string(name);
        eval(accessible_name_script(accessible_name_));
        return Status::Ok;
    }

    Status focus_webview() override { return focus_webview_impl(); }

    Status set_tab_cycle(bool cycle) override {
        tab_cycle_ = cycle;
        eval(tab_cycle_script(tab_cycle_));
        return Status::Ok;
    }

   protected:
    // 导航完成后调用：页面重置后重新下发名称与焦点循环设置。
    void reapply_accessibility() {
        if (!accessible_name_.empty()) {
            eval(accessible_name_script(accessible_name_));
        }
        if (tab_cycle_) {
            eval(tab_cycle_script(true));
        }
    }

    // 后端把原生键盘焦点移入 Web 内容。
    virtual Status focus_webview_impl() { return Status::NotSupported; }

   private:
    std::string accessible_name_;
    bool tab_cycle_ = false;
};

}  // namespace fns::kernel::detail
