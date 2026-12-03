#include "fns/kernel/runtime.h"

#include <string>
#include <string_view>
#include <utility>

namespace fns::kernel {

bool Runtime::set_menu_bar(Menu menu) {
    if (!validate_menu(menu).empty()) {
        return false;
    }
    menu_bar_ = std::move(menu);
    for (auto& slot : windows_) {
        apply_menu_bar(slot);
    }
    return true;
}

const Menu& Runtime::menu_bar() const noexcept { return menu_bar_; }

void Runtime::apply_menu_bar(WindowSlot& slot) {
    if (!platform_ || !slot.window) {
        return;
    }
    // 空菜单也要安装：macOS 的 Cmd+Q 依赖主菜单里的应用菜单提供
    // terminate: 的 key equivalent，否则系统级退出手势完全无响应。
    // Windows/Linux 没有这个约定，空菜单保持不装（避免多出一条空菜单栏）。
    if (menu_bar_.empty() && platform_->info().name != "cocoa") {
        return;
    }
    // 回调可能在 WebView 重建后触发，因此捕获槽位索引而不是裸指针。
    const std::size_t index = static_cast<std::size_t>(&slot - windows_.data());
    (void)platform_->set_menu_bar(*slot.window, menu_bar_, [this, index](std::string_view id) {
        const MenuItem* item = find_menu_item(menu_bar_, id);
        if (item != nullptr && item->standard != StandardEditCommand::None) {
            (void)perform_standard_edit(item->standard, index);
            return;
        }
        events_.publish("menu.command", id);
    });
}

}  // namespace fns::kernel
