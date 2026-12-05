// 快捷键组合文本解析的表驱动用例（#8 WP1，fns/kernel/hotkey.h）。
// 纯函数、无平台依赖，三平台均可运行。
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/hotkey.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::format_hotkey_combo;
using fns::kernel::HotkeyCombo;
using fns::kernel::HotkeyKey;
using fns::kernel::kHotkeyModAlt;
using fns::kernel::kHotkeyModCtrl;
using fns::kernel::kHotkeyModShift;
using fns::kernel::kHotkeyModSuper;
using fns::kernel::parse_hotkey_combo;

struct GoodCase {
    std::string_view input;
    unsigned modifiers;
    HotkeyKey key;
    std::string_view normalized;
};

constexpr unsigned kCA = kHotkeyModCtrl | kHotkeyModAlt;
constexpr unsigned kCS = kHotkeyModCtrl | kHotkeyModShift;

std::vector<GoodCase> good_cases() {
    return {
        {"Ctrl+Alt+M", kCA, HotkeyKey::M, "Ctrl+Alt+M"},
        {"ctrl+alt+m", kCA, HotkeyKey::M, "Ctrl+Alt+M"},
        {"CTRL + ALT + M", kCA, HotkeyKey::M, "Ctrl+Alt+M"},
        {"  Ctrl\t+\tAlt+  M \n", kCA, HotkeyKey::M, "Ctrl+Alt+M"},
        {"Ctrl+Shift+Tab", kCS, HotkeyKey::Tab, "Ctrl+Shift+Tab"},
        {"Alt+F4", kHotkeyModAlt, HotkeyKey::F4, "Alt+F4"},
        {"Super+D", kHotkeyModSuper, HotkeyKey::D, "Super+D"},
        // Win/Cmd 是 Super 的别名，归一后统一拼 Super。
        {"Win+Shift+S", kHotkeyModSuper | kHotkeyModShift, HotkeyKey::S, "Shift+Super+S"},
        {"Cmd+K", kHotkeyModSuper, HotkeyKey::K, "Super+K"},
        {"Ctrl+Space", kHotkeyModCtrl, HotkeyKey::Space, "Ctrl+Space"},
        {"Ctrl+Enter", kHotkeyModCtrl, HotkeyKey::Enter, "Ctrl+Enter"},
        {"Alt+Return", kHotkeyModAlt, HotkeyKey::Enter, "Alt+Enter"},
        {"Ctrl+Esc", kHotkeyModCtrl, HotkeyKey::Escape, "Ctrl+Esc"},
        {"Ctrl+Escape", kHotkeyModCtrl, HotkeyKey::Escape, "Ctrl+Esc"},
        {"Ctrl+Up", kHotkeyModCtrl, HotkeyKey::Up, "Ctrl+Up"},
        {"Alt+ArrowLeft", kHotkeyModAlt, HotkeyKey::Left, "Alt+Left"},
        {"Ctrl+Alt+Shift+Super+F12", kCA | kHotkeyModShift | kHotkeyModSuper, HotkeyKey::F12,
         "Ctrl+Alt+Shift+Super+F12"},
        {"Ctrl+0", kHotkeyModCtrl, HotkeyKey::D0, "Ctrl+0"},
        {"Ctrl+9", kHotkeyModCtrl, HotkeyKey::D9, "Ctrl+9"},
        {"Shift+F24", kHotkeyModShift, HotkeyKey::F24, "Shift+F24"},
        // 修饰键书写顺序不影响归一（输出固定 Ctrl→Alt→Shift→Super 序）。
        {"Alt+Ctrl+Z", kCA, HotkeyKey::Z, "Ctrl+Alt+Z"},
    };
}

std::vector<std::string_view> bad_cases() {
    return {
        "",              // 空串
        "M",             // 裸键：必须至少一个修饰键
        "F5",            // 裸功能键
        "Ctrl",          // 只有修饰键
        "Ctrl+",         // 尾部空 token
        "+M",            // 头部空 token
        "Ctrl++M",       // 空 token
        "Ctrl+M+Alt+X",  // 两个主键
        "M+Ctrl",        // 主键不在末位
        "Ctrl+Ctrl+M",   // 重复修饰键
        "Shift+shift+Tab",
        "Ctrl+F0",      // F0 越界
        "Ctrl+F25",     // 超出 F1-F24
        "Ctrl+AB",      // 多字母 token
        "Ctrl+Meta+M",  // 未定义修饰键名
        "Ctrl+PageUp",  // 不在支持清单
        "Ctrl+@",       // 符号键不支持
        "Super+Super+M",
        "Ctrl+Menu",
    };
}

}  // namespace

int main() {
    for (const auto& c : good_cases()) {
        const auto parsed = parse_hotkey_combo(c.input);
        if (!parsed.has_value()) {
            std::fprintf(stderr, "FAIL: expected parse ok for '%s'\n",
                         std::string(c.input).c_str());
            ++g_failures;
            continue;
        }
        CHECK(parsed->modifiers == c.modifiers);
        CHECK(parsed->key == c.key);
        CHECK(format_hotkey_combo(*parsed) == c.normalized);
        // parse(format(x)) == x：规范化文本再解析得到同一组合。
        const auto again = parse_hotkey_combo(format_hotkey_combo(*parsed));
        CHECK(again.has_value() && again->modifiers == parsed->modifiers &&
              again->key == parsed->key);
    }
    for (const auto& input : bad_cases()) {
        if (parse_hotkey_combo(input).has_value()) {
            std::fprintf(stderr, "FAIL: expected parse reject for '%s'\n",
                         std::string(input).c_str());
            ++g_failures;
        }
    }
    // 键名与修饰键名接口的基本形状。
    CHECK(fns::kernel::hotkey_key_name(HotkeyKey::M) == "M");
    CHECK(fns::kernel::hotkey_key_name(HotkeyKey::D7) == "7");
    CHECK(fns::kernel::hotkey_key_name(HotkeyKey::F23) == "F23");
    CHECK(fns::kernel::hotkey_modifier_name(kHotkeyModSuper) == "Super");
    CHECK(fns::kernel::hotkey_modifier_name(0) == "");

    std::printf("hotkey_combo_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
