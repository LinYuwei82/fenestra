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
    if (!platform_ || !slot.window || menu_bar_.empty()) {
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
