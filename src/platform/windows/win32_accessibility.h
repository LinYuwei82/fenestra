#pragma once

#include "fns/kernel/accessibility.h"
#include "fns/kernel/platform.h"
#include "../webview_accessibility.h"

namespace fns::kernel::win32_detail {

// Win32 无障碍能力：SystemParametersInfo 读取屏幕阅读器/高对比度/动画偏好。
// HMENU 没有独立的无障碍名称 API，菜单名称回退到 label。
class AccessibilityPlatformBase : public Platform {
   public:
    AccessibilitySupport accessibility_support() const override;
    AccessibilityPreferences accessibility_preferences() const override;
};

}  // namespace fns::kernel::win32_detail
