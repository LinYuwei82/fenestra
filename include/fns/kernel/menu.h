#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

// 菜单项类型：命令、分隔符、子菜单。
enum class MenuItemKind { Command, Separator, Submenu };

// 标准编辑动作：映射到平台原生编辑通道（macOS selector / WebView 编辑命令），
// 而不是作为普通命令回调。None 表示普通命令。
enum class StandardEditCommand {
    None,
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    Delete,
    SelectAll,
};

// 标准编辑命令的稳定 id；None 返回空字符串。
std::string_view standard_edit_command_id(StandardEditCommand command) noexcept;

// 平台无关的菜单模型。托盘菜单与应用菜单栏共用同一套结构，
// 具体渲染由平台后端负责。
struct MenuItem {
    MenuItemKind kind = MenuItemKind::Command;
    // 命令唯一标识；点击后经回调原样回传。Separator 忽略。
    std::string id;
    std::string label;
    // 可选的快捷键展示文案（如 "Ctrl+Q"）；是否真正注册由平台决定。
    std::string accelerator;
    bool enabled = true;
    bool checked = false;
    // 仅 Submenu 使用。
    std::vector<MenuItem> children;
    // 屏幕阅读器朗读的名称；为空时回退到 label。
    // 后端不支持独立名称（如 Win32 菜单句柄）时忽略，可通过
    // Platform::accessibility_support().menu_accessible_names 查询。
    std::string accessible_name;
    // 非 None 时走原生编辑通道，选中不会发布 menu.command。
    StandardEditCommand standard = StandardEditCommand::None;
};

using Menu = std::vector<MenuItem>;

// 链式构建菜单，避免手写嵌套初始化列表。
class MenuBuilder {
   public:
    MenuBuilder& command(std::string id, std::string label, bool enabled = true,
                         bool checked = false);
    // 标准编辑项：自动使用 standard_edit_command_id(command) 作为命令 id。
    MenuBuilder& standard(StandardEditCommand command, std::string label,
                          std::string accelerator = {}, bool enabled = true);
    MenuBuilder& separator();
    MenuBuilder& submenu(std::string label, Menu children = {});
    Menu build() const;

   private:
    Menu items_;
};

// 校验菜单结构：命令 id 非空且整棵树内唯一；子菜单非空；
// 分隔符不得携带 id 或子项。合法返回空字符串，否则返回原因。
std::string validate_menu(const Menu& menu);

// 深度优先查找命令 id；不存在返回 nullptr。
const MenuItem* find_menu_item(const Menu& menu, std::string_view id);

// 深度优先统计命令项数量（不含分隔符与子菜单标题）。
std::size_t count_menu_commands(const Menu& menu) noexcept;

}  // namespace fns::kernel
