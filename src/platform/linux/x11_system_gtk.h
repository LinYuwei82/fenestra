#pragma once

#include <gtk/gtk.h>

#include <functional>
#include <optional>
#include <string_view>

#include "fns/kernel/dialog.h"
#include "fns/kernel/menu.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/secret_store.h"
#include "fns/kernel/tray.h"

namespace fns::kernel::gtk_detail {

// GtkStatusIcon / GtkMenuBar / notify-send 的 GTK 实现。
// 必须在 GTK 主线程调用。
class SystemIntegration {
   public:
    SystemIntegration() = default;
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
    // window 的直接子控件为垂直 GtkBox 时，把菜单栏插入其顶部。
    bool set_menu_bar(GtkWidget* window, const Menu& menu,
                      std::function<void(std::string_view)> command);
    // GtkFileChooserNative 非阻塞文件对话框；回调在 GTK 主线程触发。
    bool show_file_dialog(GtkWidget* parent, const FileDialogOptions& options,
                          FileDialogCallback callback);

   private:
    static void on_activate(GtkStatusIcon* icon, gpointer user_data);
    static void on_popup_menu(GtkStatusIcon* icon, guint button, guint activate_time,
                              gpointer user_data);
    static void on_tray_command(GtkMenuItem* item, gpointer user_data);
    static void on_bar_command(GtkMenuItem* item, gpointer user_data);
    static void on_clipboard_get(GtkClipboard* clipboard, GtkSelectionData* data, guint info,
                                 gpointer user_data);
    static void on_clipboard_clear(GtkClipboard* clipboard, gpointer user_data);
    // 递归把菜单模型附加到菜单容器；command_callback 绑定命令 id 的分发目标。
    static void append_items(GtkWidget* shell, const Menu& items, GCallback command_callback,
                             SystemIntegration* owner);

    GtkStatusIcon* status_icon_ = nullptr;
    GtkWidget* tray_menu_ = nullptr;
    GtkWidget* menu_bar_ = nullptr;
    // 剪贴板所有权期间的数据必须由宿主持有，直到失去所有权。
    std::string clipboard_html_;
    std::string clipboard_text_;
    std::string clipboard_image_png_;
    std::function<void()> activate_;
    std::function<void(std::string_view)> tray_command_;
    std::function<void(std::string_view)> bar_command_;
};

}  // namespace fns::kernel::gtk_detail
