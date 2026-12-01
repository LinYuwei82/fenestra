#pragma once

#import <Cocoa/Cocoa.h>

#include <functional>
#include <string_view>

#include "fns/kernel/menu.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/tray.h"

@class FnsMenuTarget;
@class FnsTrayTarget;

namespace fns::kernel::cocoa_detail {

// NSStatusItem / NSMenu / NSUserNotification 的 Cocoa 实现。
// 必须在主线程调用（AppKit 要求）。
class SystemIntegration {
   public:
    SystemIntegration();
    ~SystemIntegration();

    SystemIntegration(const SystemIntegration&) = delete;
    SystemIntegration& operator=(const SystemIntegration&) = delete;

    bool tray_supported() const noexcept { return true; }
    bool tray_show(const TrayOptions& options);
    void tray_hide();
    bool tray_set_tooltip(std::string_view tooltip);
    bool tray_set_menu(const Menu& menu);
    void tray_set_handlers(std::function<void()> activate,
                           std::function<void(std::string_view)> command);
    bool notify(const Notification& notification);
    bool set_menu_bar(NSWindow* window, const Menu& menu,
                      std::function<void(std::string_view)> command);

   private:
    NSStatusItem* status_item_ = nil;
    NSMenu* tray_menu_ = nil;
    NSMenu* bar_menu_ = nil;
    FnsMenuTarget* tray_menu_target_ = nil;
    FnsTrayTarget* tray_target_ = nil;
    FnsMenuTarget* bar_target_ = nil;
    std::function<void()> activate_;
    std::function<void(std::string_view)> tray_command_;
    std::function<void(std::string_view)> bar_command_;
};

}  // namespace fns::kernel::cocoa_detail
