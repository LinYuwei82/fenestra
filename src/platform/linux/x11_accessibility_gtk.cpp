#include "x11_accessibility_gtk.h"

#include <cstring>
#include <string>

namespace fns::kernel::gtk_detail {

Status apply_accessible_name(GtkWidget* widget, std::string_view name) {
    if (widget == nullptr || name.empty()) {
        return Status::InvalidArgument;
    }
    AtkObject* accessible = gtk_widget_get_accessible(widget);
    if (accessible == nullptr) {
        return Status::NotSupported;
    }
    const std::string text(name);
    atk_object_set_name(accessible, text.c_str());
    return Status::Ok;
}

Status apply_accessible_role(GtkWidget* widget, AccessibleRole role) {
    if (widget == nullptr) {
        return Status::InvalidArgument;
    }
    AtkObject* accessible = gtk_widget_get_accessible(widget);
    if (accessible == nullptr) {
        return Status::NotSupported;
    }
    AtkRole atk_role = ATK_ROLE_WINDOW;
    switch (role) {
        case AccessibleRole::Window:
            atk_role = ATK_ROLE_WINDOW;
            break;
        case AccessibleRole::Dialog:
            atk_role = ATK_ROLE_DIALOG;
            break;
        case AccessibleRole::Alert:
            atk_role = ATK_ROLE_ALERT;
            break;
        case AccessibleRole::Application:
            return Status::NotSupported;
    }
    atk_object_set_role(accessible, atk_role);
    return Status::Ok;
}

AccessibilitySupport AccessibilityPlatformBase::accessibility_support() const {
    AccessibilitySupport support;
    support.screen_reader = true;
    support.focus_management = true;
    support.system_preferences = true;
    support.menu_accessible_names = true;
    support.tray_accessible_names = true;
    support.notification_accessible_names = true;
    return support;
}

AccessibilityPreferences AccessibilityPlatformBase::accessibility_preferences() const {
    AccessibilityPreferences preferences;
    preferences.supported = true;

    GtkSettings* settings = gtk_settings_get_default();
    if (settings != nullptr) {
        // gtk-enable-animations 为 FALSE 表示用户要求减少动画。
        gboolean animations = TRUE;
        g_object_get(settings, "gtk-enable-animations", &animations, nullptr);
        preferences.reduce_motion = animations == FALSE;

        gchar* theme = nullptr;
        g_object_get(settings, "gtk-theme-name", &theme, nullptr);
        if (theme != nullptr) {
            preferences.high_contrast = std::strstr(theme, "HighContrast") != nullptr;
            g_free(theme);
        }
    }

    // AT-SPI 总线地址由屏幕阅读器/无障碍框架注入。
    const gchar* bus = g_getenv("AT_SPI_BUS_ADDRESS");
    preferences.screen_reader = bus != nullptr && *bus != '\0';
    return preferences;
}

}  // namespace fns::kernel::gtk_detail
