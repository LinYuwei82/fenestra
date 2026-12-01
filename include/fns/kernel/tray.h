#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/menu.h"

namespace fns::kernel {

class Platform;

// 托盘图标参数。icon_path 为空时使用平台内置默认图标。
struct TrayOptions {
    std::string tooltip = "Fenestra";
    std::string icon_path;
    // 屏幕阅读器朗读的名称；为空时回退到 tooltip。
    // 后端不支持独立名称时（可通过 accessibility_support().tray_accessible_names 查询）
    // 退回 tooltip。
    std::string accessible_name;
};

// 托盘图标：显示/隐藏、提示文案、右键菜单与激活回调。
// 实际渲染由 Platform 后端完成；无头后端 supported() 返回 false。
class TrayIcon {
   public:
    explicit TrayIcon(Platform& platform);
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    // 当前平台是否具备托盘能力。
    bool supported() const;

    bool show(const TrayOptions& options = {});
    void hide();
    bool visible() const;

    bool set_tooltip(std::string_view tooltip);
    bool set_menu(Menu menu);

    // 左键单击/双击托盘图标时触发。
    void on_activate(std::function<void()> handler);
    // 点击菜单命令时触发，参数为该命令的 id。
    void on_command(std::function<void(std::string_view)> handler);

   private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace fns::kernel
