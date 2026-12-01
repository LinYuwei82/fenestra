#include "win32_accessibility.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace fns::kernel::win32_detail {

AccessibilitySupport AccessibilityPlatformBase::accessibility_support() const {
    AccessibilitySupport support;
    support.screen_reader = true;
    support.focus_management = true;
    support.system_preferences = true;
    // 托盘 szTip 与通知 szInfoTitle 由屏幕阅读器朗读，可作为无障碍名称。
    support.tray_accessible_names = true;
    support.notification_accessible_names = true;
    // 菜单句柄不支持独立名称，屏幕阅读器读取菜单文本。
    support.menu_accessible_names = false;
    return support;
}

AccessibilityPreferences AccessibilityPlatformBase::accessibility_preferences() const {
    AccessibilityPreferences preferences;
    preferences.supported = true;

    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) != FALSE) {
        preferences.high_contrast = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }

    // SPI_GETCLIENTAREAANIMATION 为 FALSE 表示用户关闭了界面动画。
    BOOL animations = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0) != FALSE) {
        preferences.reduce_motion = animations == FALSE;
    }

    BOOL screen_reader = FALSE;
    if (SystemParametersInfoW(SPI_GETSCREENREADER, 0, &screen_reader, 0) != FALSE) {
        preferences.screen_reader = screen_reader != FALSE;
    }
    return preferences;
}

}  // namespace fns::kernel::win32_detail
