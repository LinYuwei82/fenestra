#include "x11_system_gtk.h"

#include <string>
#include <utility>

#include "fns/kernel/notification.h"
#include "x11_accessibility_gtk.h"

#if defined(FNS_HAVE_LIBSECRET)
#include <libsecret/secret.h>
#endif

namespace fns::kernel::gtk_detail {
namespace {

constexpr char kCommandKey[] = "fns-command";

#if defined(FNS_HAVE_LIBSECRET)
// libsecret 的稳定 schema：service/account 组合唯一定位条目。
// 逐字段赋值，避免 GCC 对结构体保留字段的 missing-field-initializers 告警。
const SecretSchema* secret_schema() {
    static const SecretSchema schema = [] {
        SecretSchema value{};
        value.name = "com.fenestra.Secret";
        value.flags = SECRET_SCHEMA_NONE;
        value.attributes[0] = {"service", SECRET_SCHEMA_ATTRIBUTE_STRING};
        value.attributes[1] = {"account", SECRET_SCHEMA_ATTRIBUTE_STRING};
        return value;
    }();
    return &schema;
}
#endif

std::string command_id(GtkMenuItem* item) {
    const auto* id = static_cast<const gchar*>(g_object_get_data(G_OBJECT(item), kCommandKey));
    return id != nullptr ? std::string(id) : std::string{};
}

}  // namespace

SystemIntegration::~SystemIntegration() {
    tray_hide();
    if (tray_menu_ != nullptr) {
        gtk_widget_destroy(tray_menu_);
    }
    if (menu_bar_ != nullptr) {
        gtk_widget_destroy(menu_bar_);
    }
}

void SystemIntegration::append_items(GtkWidget* shell, const Menu& items,
                                     GCallback command_callback, SystemIntegration* owner) {
    for (const MenuItem& item : items) {
        switch (item.kind) {
            case MenuItemKind::Separator: {
                GtkWidget* separator = gtk_separator_menu_item_new();
                gtk_menu_shell_append(GTK_MENU_SHELL(shell), separator);
                break;
            }
            case MenuItemKind::Submenu: {
                GtkWidget* parent = gtk_menu_item_new_with_label(item.label.c_str());
                if (!item.accessible_name.empty()) {
                    (void)apply_accessible_name(parent, item.accessible_name);
                }
                GtkWidget* child = gtk_menu_new();
                append_items(child, item.children, command_callback, owner);
                gtk_menu_item_set_submenu(GTK_MENU_ITEM(parent), child);
                gtk_menu_shell_append(GTK_MENU_SHELL(shell), parent);
                break;
            }
            case MenuItemKind::Command: {
                GtkWidget* entry = item.checked
                                       ? gtk_check_menu_item_new_with_label(item.label.c_str())
                                       : gtk_menu_item_new_with_label(item.label.c_str());
                if (item.checked) {
                    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(entry), TRUE);
                }
                if (!item.accessible_name.empty()) {
                    (void)apply_accessible_name(entry, item.accessible_name);
                }
                gtk_widget_set_sensitive(entry, item.enabled ? TRUE : FALSE);
                g_object_set_data_full(G_OBJECT(entry), kCommandKey, g_strdup(item.id.c_str()),
                                       g_free);
                g_signal_connect(entry, "activate", command_callback, owner);
                gtk_menu_shell_append(GTK_MENU_SHELL(shell), entry);
                break;
            }
        }
    }
}

bool SystemIntegration::tray_show(const TrayOptions& options) {
    if (status_icon_ == nullptr) {
        if (!options.icon_path.empty() &&
            g_file_test(options.icon_path.c_str(), G_FILE_TEST_EXISTS)) {
            status_icon_ = gtk_status_icon_new_from_file(options.icon_path.c_str());
        } else {
            status_icon_ = gtk_status_icon_new_from_icon_name("application-x-executable");
        }
        if (status_icon_ == nullptr) {
            return false;
        }
        g_signal_connect(status_icon_, "activate", G_CALLBACK(on_activate), this);
        g_signal_connect(status_icon_, "popup-menu", G_CALLBACK(on_popup_menu), this);
    }
    const std::string tooltip = options.tooltip.empty() ? std::string("Fenestra") : options.tooltip;
    gtk_status_icon_set_tooltip_text(status_icon_, tooltip.c_str());
    // GtkStatusIcon 的 title 是 ATK 无障碍名称，可与 tooltip 独立设置。
    if (!options.accessible_name.empty()) {
        gtk_status_icon_set_title(status_icon_, options.accessible_name.c_str());
    }
    gtk_status_icon_set_visible(status_icon_, TRUE);
    return true;
}

void SystemIntegration::tray_hide() {
    if (status_icon_ != nullptr) {
        gtk_status_icon_set_visible(status_icon_, FALSE);
    }
}

bool SystemIntegration::tray_set_tooltip(std::string_view tooltip) {
    if (status_icon_ == nullptr || tooltip.empty()) {
        return false;
    }
    gtk_status_icon_set_tooltip_text(status_icon_, std::string(tooltip).c_str());
    return true;
}

bool SystemIntegration::tray_set_menu(const Menu& menu) {
    if (!validate_menu(menu).empty()) {
        return false;
    }
    if (tray_menu_ != nullptr) {
        gtk_widget_destroy(tray_menu_);
        tray_menu_ = nullptr;
    }
    if (menu.empty()) {
        return true;
    }
    tray_menu_ = gtk_menu_new();
    append_items(tray_menu_, menu, G_CALLBACK(on_tray_command), this);
    gtk_widget_show_all(tray_menu_);
    return true;
}

void SystemIntegration::tray_set_handlers(std::function<void()> activate,
                                          std::function<void(std::string_view)> command) {
    activate_ = std::move(activate);
    tray_command_ = std::move(command);
}

void SystemIntegration::on_activate(GtkStatusIcon* icon, gpointer user_data) {
    (void)icon;
    auto* self = static_cast<SystemIntegration*>(user_data);
    if (self != nullptr && self->activate_) {
        self->activate_();
    }
}

void SystemIntegration::on_popup_menu(GtkStatusIcon* icon, guint button, guint activate_time,
                                      gpointer user_data) {
    (void)icon;
    (void)button;
    (void)activate_time;
    auto* self = static_cast<SystemIntegration*>(user_data);
    if (self == nullptr || self->tray_menu_ == nullptr) {
        return;
    }
    gtk_menu_popup_at_pointer(GTK_MENU(self->tray_menu_), nullptr);
}

void SystemIntegration::on_tray_command(GtkMenuItem* item, gpointer user_data) {
    auto* self = static_cast<SystemIntegration*>(user_data);
    const std::string id = command_id(item);
    if (self != nullptr && !id.empty() && self->tray_command_) {
        self->tray_command_(id);
    }
}

void SystemIntegration::on_bar_command(GtkMenuItem* item, gpointer user_data) {
    auto* self = static_cast<SystemIntegration*>(user_data);
    const std::string id = command_id(item);
    if (self != nullptr && !id.empty() && self->bar_command_) {
        self->bar_command_(id);
    }
}

bool SystemIntegration::notify(const Notification& notification) {
    if (!valid_notification(notification)) {
        return false;
    }
    gchar* program = g_find_program_in_path("notify-send");
    if (program == nullptr) {
        return false;
    }
    g_free(program);

    gchar* argv[] = {const_cast<gchar*>("notify-send"), const_cast<gchar*>("--app-name=Fenestra"),
                     const_cast<gchar*>(notification.accessible_name.empty()
                                            ? notification.title.c_str()
                                            : notification.accessible_name.c_str()),
                     const_cast<gchar*>(notification.body.c_str()), nullptr};
    GError* error = nullptr;
    const gboolean spawned = g_spawn_async(nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr,
                                           nullptr, nullptr, &error);
    if (error != nullptr) {
        g_error_free(error);
    }
    return spawned != FALSE;
}

bool SystemIntegration::clipboard_set_text(std::string_view text) {
    GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    if (clipboard == nullptr) {
        return false;
    }
    const std::string owned(text);
    gtk_clipboard_set_text(clipboard, owned.c_str(), static_cast<gint>(owned.size()));
    return true;
}

std::optional<std::string> SystemIntegration::clipboard_get_text() const {
    GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    if (clipboard == nullptr) {
        return std::nullopt;
    }
    gchar* text = gtk_clipboard_wait_for_text(clipboard);
    if (text == nullptr) {
        return std::nullopt;
    }
    std::string result(text);
    g_free(text);
    return result;
}

bool SystemIntegration::secret_write(const Secret& secret) {
    if (validate_secret(secret) != Status::Ok) {
        return false;
    }
#if defined(FNS_HAVE_LIBSECRET)
    GError* error = nullptr;
    const gboolean ok = secret_password_store_sync(
        secret_schema(), SECRET_COLLECTION_DEFAULT, "Fenestra credential", secret.secret.c_str(),
        nullptr, &error, "service", secret.service.c_str(), "account", secret.account.c_str(),
        static_cast<const gchar*>(nullptr));
    if (error != nullptr) {
        g_error_free(error);
    }
    return ok != FALSE;
#else
    return false;
#endif
}

std::optional<std::string> SystemIntegration::secret_read(std::string_view service,
                                                          std::string_view account) const {
#if defined(FNS_HAVE_LIBSECRET)
    GError* error = nullptr;
    gchar* password = secret_password_lookup_sync(
        secret_schema(), nullptr, &error, "service", std::string(service).c_str(), "account",
        std::string(account).c_str(), static_cast<const gchar*>(nullptr));
    if (error != nullptr) {
        g_error_free(error);
    }
    if (password == nullptr) {
        return std::nullopt;
    }
    std::string result(password);
    secret_password_free(password);
    return result;
#else
    (void)service;
    (void)account;
    return std::nullopt;
#endif
}

bool SystemIntegration::secret_delete(std::string_view service, std::string_view account) {
#if defined(FNS_HAVE_LIBSECRET)
    GError* error = nullptr;
    const gboolean removed = secret_password_clear_sync(
        secret_schema(), nullptr, &error, "service", std::string(service).c_str(), "account",
        std::string(account).c_str(), static_cast<const gchar*>(nullptr));
    const bool failed = error != nullptr;
    if (error != nullptr) {
        g_error_free(error);
    }
    // 未找到条目（无错误返回 FALSE）也视为成功，保证删除幂等。
    return removed != FALSE || !failed;
#else
    (void)service;
    (void)account;
    return false;
#endif
}

bool SystemIntegration::set_menu_bar(GtkWidget* window, const Menu& menu,
                                     std::function<void(std::string_view)> command) {
    if (window == nullptr || !validate_menu(menu).empty()) {
        return false;
    }
    GtkWidget* content = gtk_bin_get_child(GTK_BIN(window));
    if (content == nullptr || !GTK_IS_BOX(content)) {
        return false;
    }

    if (menu_bar_ != nullptr) {
        gtk_widget_destroy(menu_bar_);
        menu_bar_ = nullptr;
    }
    bar_command_ = std::move(command);
    if (menu.empty()) {
        return true;
    }

    menu_bar_ = gtk_menu_bar_new();
    append_items(menu_bar_, menu, G_CALLBACK(on_bar_command), this);
    gtk_box_pack_start(GTK_BOX(content), menu_bar_, FALSE, FALSE, 0);
    gtk_box_reorder_child(GTK_BOX(content), menu_bar_, 0);
    gtk_widget_show_all(menu_bar_);
    return true;
}

}  // namespace fns::kernel::gtk_detail
