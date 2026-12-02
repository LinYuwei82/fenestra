#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/dialog.h"
#include "fns/kernel/menu.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/secret_store.h"
#include "fns/kernel/tray.h"

namespace fns::kernel::win32_detail {

// 托盘、系统通知与应用菜单栏的 Win32 实现。
// 所有方法必须在创建窗口的 UI 线程调用（Shell_NotifyIcon 的语义要求）。
class SystemIntegration {
   public:
    SystemIntegration();
    ~SystemIntegration();

    SystemIntegration(const SystemIntegration&) = delete;
    SystemIntegration& operator=(const SystemIntegration&) = delete;

    bool tray_supported() const noexcept { return sink_ != nullptr; }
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
    bool set_menu_bar(HWND hwnd, const Menu& menu, std::function<void(std::string_view)> command);
    // IFileDialog 模态文件对话框；Show 在 UI 线程泵消息，返回后同步触发回调。
    bool show_file_dialog(HWND parent, const FileDialogOptions& options,
                          FileDialogCallback callback);

    // 由窗口的 WM_COMMAND 转发；命中已注册命令返回 true。
    bool dispatch_menu_command(UINT command);

    // 托盘消息窗口的消息过程；注册窗口类时需要可见。
    static LRESULT CALLBACK sink_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);

   private:
    LRESULT handle(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
    void show_tray_menu();
    void load_icon(std::string_view icon_path);
    void cancel_balloon_timer();

    HWND sink_ = nullptr;
    bool visible_ = false;
    // 通知触发的临时托盘图标，气泡计时结束后自动移除。
    bool ephemeral_ = false;
    HICON icon_ = nullptr;
    bool owns_icon_ = false;
    HMENU bar_handle_ = nullptr;
    std::wstring tooltip_ = L"Fenestra";
    Menu tray_menu_;
    std::vector<std::string> tray_ids_;
    std::vector<std::string> bar_ids_;
    std::function<void()> activate_;
    std::function<void(std::string_view)> tray_command_;
    std::function<void(std::string_view)> bar_command_;
    UINT_PTR balloon_timer_ = 0;
};

}  // namespace fns::kernel::win32_detail
