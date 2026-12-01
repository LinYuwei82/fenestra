#include "fns/kernel/tray.h"

#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/platform.h"

namespace fns::kernel {

class TrayIcon::Impl {
   public:
    explicit Impl(Platform& platform) : platform(platform) {}

    Platform& platform;
    bool visible = false;
    std::string tooltip = "Fenestra";
    Menu menu;
    std::function<void()> activate;
    std::function<void(std::string_view)> command;
};

TrayIcon::TrayIcon(Platform& platform) : impl_(std::make_unique<Impl>(platform)) {
    // 稳定跳板：平台保存的闭包始终指向本对象，处理器可随时替换。
    impl_->platform.tray_set_handlers(
        [this] {
            if (impl_->activate) {
                impl_->activate();
            }
        },
        [this](std::string_view id) {
            if (impl_->command) {
                impl_->command(id);
            }
        });
}

TrayIcon::~TrayIcon() {
    if (impl_->visible) {
        impl_->platform.tray_hide();
    }
    impl_->platform.tray_set_handlers(nullptr, nullptr);
}

bool TrayIcon::supported() const { return impl_->platform.tray_supported(); }

bool TrayIcon::show(const TrayOptions& options) {
    impl_->tooltip = options.tooltip.empty() ? std::string("Fenestra") : options.tooltip;
    const bool shown = impl_->platform.tray_show(options);
    impl_->visible = shown;
    return shown;
}

void TrayIcon::hide() {
    impl_->platform.tray_hide();
    impl_->visible = false;
}

bool TrayIcon::visible() const { return impl_->visible; }

bool TrayIcon::set_tooltip(std::string_view tooltip) {
    if (tooltip.empty()) {
        return false;
    }
    impl_->tooltip = std::string(tooltip);
    if (!impl_->visible) {
        return true;
    }
    return impl_->platform.tray_set_tooltip(impl_->tooltip);
}

bool TrayIcon::set_menu(Menu menu) {
    if (!validate_menu(menu).empty()) {
        return false;
    }
    impl_->menu = std::move(menu);
    return impl_->platform.tray_set_menu(impl_->menu);
}

void TrayIcon::on_activate(std::function<void()> handler) { impl_->activate = std::move(handler); }

void TrayIcon::on_command(std::function<void(std::string_view)> handler) {
    impl_->command = std::move(handler);
}

}  // namespace fns::kernel
