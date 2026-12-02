#include "fns/kernel/menu.h"

#include <string>
#include <unordered_set>
#include <utility>

namespace fns::kernel {
namespace {

bool empty_or_valid(std::string_view text) noexcept {
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
            return false;
        }
    }
    return true;
}

std::string validate_items(const Menu& menu, std::unordered_set<std::string>& seen) {
    for (const MenuItem& item : menu) {
        if (item.standard != StandardEditCommand::None && item.kind != MenuItemKind::Command) {
            return "standard edit action requires a command item";
        }
        switch (item.kind) {
            case MenuItemKind::Separator:
                if (!item.id.empty() || !item.children.empty()) {
                    return "separator must not carry id or children";
                }
                if (!item.label.empty()) {
                    return "separator must not carry label";
                }
                break;
            case MenuItemKind::Submenu:
                if (!item.id.empty()) {
                    return "submenu must not carry id";
                }
                if (!empty_or_valid(item.label)) {
                    return "submenu label contains control characters";
                }
                if (!empty_or_valid(item.accessible_name)) {
                    return "submenu accessible name contains control characters";
                }
                if (item.children.empty()) {
                    return "submenu must not be empty";
                }
                if (auto error = validate_items(item.children, seen); !error.empty()) {
                    return error;
                }
                break;
            case MenuItemKind::Command: {
                if (item.id.empty()) {
                    return "command id must not be empty";
                }
                if (!empty_or_valid(item.id) || !empty_or_valid(item.label) ||
                    !empty_or_valid(item.accelerator) || !empty_or_valid(item.accessible_name)) {
                    return "command contains control characters";
                }
                if (!seen.insert(item.id).second) {
                    return "duplicate command id: " + item.id;
                }
                if (!item.children.empty()) {
                    return "command must not carry children";
                }
                break;
            }
        }
    }
    return {};
}

std::size_t count_commands(const Menu& menu) noexcept {
    std::size_t total = 0;
    for (const MenuItem& item : menu) {
        if (item.kind == MenuItemKind::Command) {
            ++total;
        } else if (item.kind == MenuItemKind::Submenu) {
            total += count_commands(item.children);
        }
    }
    return total;
}

}  // namespace

std::string_view standard_edit_command_id(StandardEditCommand command) noexcept {
    switch (command) {
        case StandardEditCommand::Undo:
            return "standard.undo";
        case StandardEditCommand::Redo:
            return "standard.redo";
        case StandardEditCommand::Cut:
            return "standard.cut";
        case StandardEditCommand::Copy:
            return "standard.copy";
        case StandardEditCommand::Paste:
            return "standard.paste";
        case StandardEditCommand::Delete:
            return "standard.delete";
        case StandardEditCommand::SelectAll:
            return "standard.selectAll";
        case StandardEditCommand::None:
            break;
    }
    return {};
}

MenuBuilder& MenuBuilder::command(std::string id, std::string label, bool enabled, bool checked) {
    MenuItem item;
    item.kind = MenuItemKind::Command;
    item.id = std::move(id);
    item.label = std::move(label);
    item.enabled = enabled;
    item.checked = checked;
    items_.push_back(std::move(item));
    return *this;
}

MenuBuilder& MenuBuilder::standard(StandardEditCommand command, std::string label,
                                   std::string accelerator, bool enabled) {
    MenuItem item;
    item.kind = MenuItemKind::Command;
    item.id = std::string(standard_edit_command_id(command));
    item.label = std::move(label);
    item.accelerator = std::move(accelerator);
    item.enabled = enabled;
    item.standard = command;
    items_.push_back(std::move(item));
    return *this;
}

MenuBuilder& MenuBuilder::separator() {
    MenuItem item;
    item.kind = MenuItemKind::Separator;
    items_.push_back(std::move(item));
    return *this;
}

MenuBuilder& MenuBuilder::submenu(std::string label, Menu children) {
    MenuItem item;
    item.kind = MenuItemKind::Submenu;
    item.label = std::move(label);
    item.children = std::move(children);
    items_.push_back(std::move(item));
    return *this;
}

Menu MenuBuilder::build() const { return items_; }

std::string validate_menu(const Menu& menu) {
    std::unordered_set<std::string> seen;
    return validate_items(menu, seen);
}

const MenuItem* find_menu_item(const Menu& menu, std::string_view id) {
    for (const MenuItem& item : menu) {
        if (item.kind == MenuItemKind::Command && item.id == id) {
            return &item;
        }
        if (item.kind == MenuItemKind::Submenu) {
            if (const MenuItem* found = find_menu_item(item.children, id); found != nullptr) {
                return found;
            }
        }
    }
    return nullptr;
}

std::size_t count_menu_commands(const Menu& menu) noexcept { return count_commands(menu); }

}  // namespace fns::kernel
