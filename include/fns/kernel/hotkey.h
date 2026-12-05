#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace fns::kernel {

// 全局快捷键组合解析（#8 WP1）。纯函数、无平台依赖：组合文本
// （如 "Ctrl+Alt+M"）在这里归一为修饰键位掩码 + 主键枚举，供三后端的
// Platform::register_hotkey 实现与内核侧校验共用；表驱动用例见
// tests/hotkey_combo_test.cpp。
//
// 语法（大小写不敏感，'+' 分隔，token 两侧允许空格）：
//   combo := modifier ('+' modifier)* '+' primary
//   modifier := Ctrl | Alt | Shift | Super | Win | Cmd   （Win/Cmd 为 Super 别名）
//   primary := 单个字母 | 单个数字 | F1..F24 | Space | Enter | Return |
//              Tab | Esc | Escape | Left | Right | Up | Down |
//              ArrowLeft | ArrowRight | ArrowUp | ArrowDown
// 约束：至少一个修饰键（裸键占用系统太多，直接判非法）；主键必须恰好一个；
// 重复修饰键非法。

// 修饰键位掩码。Super 在 Win32 对应 Win 键、macOS 对应 Command、
// X11 对应 Mod4/Super。
enum HotkeyModifier : unsigned {
    kHotkeyModCtrl = 1u << 0,
    kHotkeyModAlt = 1u << 1,
    kHotkeyModShift = 1u << 2,
    kHotkeyModSuper = 1u << 3,
};

// 归一后的主键枚举。数值稳定要求：新增只追加，不重排。
enum class HotkeyKey : unsigned char {
    A = 1,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    D0,
    D1,
    D2,
    D3,
    D4,
    D5,
    D6,
    D7,
    D8,
    D9,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    F13,
    F14,
    F15,
    F16,
    F17,
    F18,
    F19,
    F20,
    F21,
    F22,
    F23,
    F24,
    Space,
    Enter,
    Tab,
    Escape,
    Left,
    Right,
    Up,
    Down,
};

struct HotkeyCombo {
    // HotkeyModifier 位或。解析成功时保证非 0。
    unsigned modifiers = 0;
    HotkeyKey key = HotkeyKey::A;
};

// 解析组合文本；非法（含空串、无修饰键、未知 token、多主键）返回 nullopt。
std::optional<HotkeyCombo> parse_hotkey_combo(std::string_view combo);

// 规范化文本回写（如 "super+ctrl+m" → "Super+Ctrl+M"，别名归一为 Super，
// Escape/Return/Arrow* 归一为 Esc/Enter/Left…）。与 parse_hotkey_combo
// 满足 parse(format(c)) == c（修饰键按 Ctrl→Alt→Shift→Super 固定序重排）。
std::string format_hotkey_combo(HotkeyCombo combo);

// 主键的规范名（"A"…"Z"、"0"…"9"、"F1"…"F24"、"Space"、"Enter"、
// "Tab"、"Esc"、"Left"/"Right"/"Up"/"Down"）。
std::string_view hotkey_key_name(HotkeyKey key) noexcept;

// 修饰键位掩码 → 规范名（"Ctrl"/"Alt"/"Shift"/"Super"）；无名返回空串。
std::string_view hotkey_modifier_name(unsigned modifier) noexcept;

}  // namespace fns::kernel
