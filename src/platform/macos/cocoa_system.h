#pragma once

#include <functional>
#include <optional>
#include <string_view>

#include "fns/kernel/menu.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/secret_store.h"
#include "fns/kernel/tray.h"

namespace fns::kernel::cocoa_detail {

// NSStatusItem / NSMenu / NSUserNotification 的 Cocoa 实现。
// 头文件保持纯 C++（ObjC 对象以 void* 持有），便于格式与头文件检查。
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
    bool clipboard_set_text(std::string_view text);
    std::optional<std::string> clipboard_get_text() const;
    bool clipboard_set_html(std::string_view html, std::string_view plain_text);
    std::optional<std::string> clipboard_get_html() const;
    bool clipboard_set_image_png(std::string_view png_bytes);
    std::optional<std::string> clipboard_get_image_png() const;
    bool secret_write(const Secret& secret);
    std::optional<std::string> secret_read(std::string_view service,
                                           std::string_view account) const;
    bool secret_delete(std::string_view service, std::string_view account);
    // window 为 NSWindow*；AppKit 主菜单是进程级，参数仅用于接口对齐。
    bool set_menu_bar(void* window, const Menu& menu,
                      std::function<void(std::string_view)> command);

   private:
    void* status_item_ = nullptr;
    void* tray_menu_ = nullptr;
    void* bar_menu_ = nullptr;
    void* tray_menu_target_ = nullptr;
    void* tray_target_ = nullptr;
    void* bar_target_ = nullptr;
    std::function<void()> activate_;
    std::function<void(std::string_view)> tray_command_;
    std::function<void(std::string_view)> bar_command_;
};

}  // namespace fns::kernel::cocoa_detail
