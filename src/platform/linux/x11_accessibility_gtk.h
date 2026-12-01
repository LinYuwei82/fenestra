#pragma once

#include <gtk/gtk.h>

#include <string_view>

#include "fns/kernel/accessibility.h"
#include "fns/kernel/platform.h"

namespace fns::kernel::gtk_detail {

// 把名称/角色写入 GTK 组件的 ATK 对象；无 ATK 对象时返回 NotSupported。
Status apply_accessible_name(GtkWidget* widget, std::string_view name);
Status apply_accessible_role(GtkWidget* widget, AccessibleRole role);

// GTK 无障碍能力：GtkSettings 读取动画/高对比度主题，环境变量判断 AT-SPI 是否启用。
class AccessibilityPlatformBase : public Platform {
   public:
    AccessibilitySupport accessibility_support() const override;
    AccessibilityPreferences accessibility_preferences() const override;
};

}  // namespace fns::kernel::gtk_detail
