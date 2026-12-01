#pragma once

#include <string>
#include <string_view>

namespace fns::kernel {

// 可访问角色：屏幕阅读器据此区分窗口语义。
// Application 只对进程级可访问元素有意义，窗口后端通常返回 NotSupported。
enum class AccessibleRole { Window, Dialog, Alert, Application };

// 角色名（用于注入前端与日志）。
std::string_view accessible_role_name(AccessibleRole role) noexcept;

// 平台无障碍能力声明：后端按自身机制实现，缺失的能力以 false 表示。
struct AccessibilitySupport {
    // 窗口与 WebView 可被屏幕阅读器识别。
    bool screen_reader = false;
    // 可编程把键盘焦点移入 WebView。
    bool focus_management = false;
    // 可读取高对比度 / 减少动画 / 屏幕阅读器开关等系统偏好。
    bool system_preferences = false;
    // 菜单项、托盘图标、通知支持独立无障碍名称。
    bool menu_accessible_names = false;
    bool tray_accessible_names = false;
    bool notification_accessible_names = false;
};

// 系统辅助功能偏好快照。supported 为 false 时其余字段不具参考意义。
struct AccessibilityPreferences {
    bool supported = false;
    bool screen_reader = false;
    bool high_contrast = false;
    bool reduce_motion = false;

    friend bool operator==(const AccessibilityPreferences&,
                           const AccessibilityPreferences&) = default;
};

// 序列化为前端可消费的 JSON 对象（camelCase 字段）。
std::string accessibility_preferences_json(const AccessibilityPreferences& preferences);

// 页面脚本：把可访问名称写入 documentElement 的 aria-label，屏幕阅读器可识别。
std::string accessible_name_script(std::string_view name);

// 页面脚本：cycle 为真时把 Tab 焦点限制在页面内并首尾循环，
// 为假时移除限制，恢复原生“Tab 到末尾绕出到宿主”的行为。
std::string tab_cycle_script(bool cycle);

// 页面脚本：把系统偏好、窗口名称与角色注入 window.__fnsAccessibility，
// 并同步到 documentElement 的 data-fns-* 属性，供应用 CSS 直接使用。
std::string accessibility_bootstrap_script(const AccessibilityPreferences& preferences,
                                           std::string_view name, AccessibleRole role);

}  // namespace fns::kernel
