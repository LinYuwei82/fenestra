#include "fns/kernel/hotkey.h"

#include <array>
#include <string>
#include <string_view>

namespace fns::kernel {
namespace {

constexpr char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

// token 归一：去首尾空白（含 tab/CR）并转小写。
std::string normalize_token(std::string_view token) {
    std::size_t begin = 0;
    std::size_t end = token.size();
    auto is_space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (begin < end && is_space(token[begin])) {
        ++begin;
    }
    while (end > begin && is_space(token[end - 1])) {
        --end;
    }
    std::string out;
    out.reserve(end - begin);
    for (std::size_t i = begin; i < end; ++i) {
        out.push_back(ascii_lower(token[i]));
    }
    return out;
}

// 修饰键 token → 位掩码；未知返回 0。
constexpr unsigned modifier_from_token(std::string_view token) {
    if (token == "ctrl") {
        return kHotkeyModCtrl;
    }
    if (token == "alt") {
        return kHotkeyModAlt;
    }
    if (token == "shift") {
        return kHotkeyModShift;
    }
    if (token == "super" || token == "win" || token == "cmd") {
        return kHotkeyModSuper;
    }
    return 0;
}

constexpr std::optional<HotkeyKey> key_from_token(std::string_view token) {
    if (token.size() == 1) {
        const char c = token[0];
        if (c >= 'a' && c <= 'z') {
            return static_cast<HotkeyKey>(static_cast<unsigned char>(HotkeyKey::A) +
                                          static_cast<unsigned char>(c - 'a'));
        }
        if (c >= '0' && c <= '9') {
            return static_cast<HotkeyKey>(static_cast<unsigned char>(HotkeyKey::D0) +
                                          static_cast<unsigned char>(c - '0'));
        }
        return std::nullopt;
    }
    if (token.size() >= 2 && token[0] == 'f') {
        bool digits = true;
        int number = 0;
        for (std::size_t i = 1; i < token.size(); ++i) {
            if (token[i] < '0' || token[i] > '9') {
                digits = false;
                break;
            }
            number = number * 10 + (token[i] - '0');
        }
        if (digits && number >= 1 && number <= 24) {
            return static_cast<HotkeyKey>(static_cast<unsigned char>(HotkeyKey::F1) +
                                          static_cast<unsigned char>(number - 1));
        }
        return std::nullopt;
    }
    if (token == "space") {
        return HotkeyKey::Space;
    }
    if (token == "enter" || token == "return") {
        return HotkeyKey::Enter;
    }
    if (token == "tab") {
        return HotkeyKey::Tab;
    }
    if (token == "esc" || token == "escape") {
        return HotkeyKey::Escape;
    }
    if (token == "left" || token == "arrowleft") {
        return HotkeyKey::Left;
    }
    if (token == "right" || token == "arrowright") {
        return HotkeyKey::Right;
    }
    if (token == "up" || token == "arrowup") {
        return HotkeyKey::Up;
    }
    if (token == "down" || token == "arrowdown") {
        return HotkeyKey::Down;
    }
    return std::nullopt;
}

}  // namespace

std::optional<HotkeyCombo> parse_hotkey_combo(std::string_view combo) {
    if (combo.empty()) {
        return std::nullopt;
    }
    std::array<std::string_view, 8> tokens{};
    std::size_t count = 0;
    std::size_t pos = 0;
    while (true) {
        const std::size_t sep = combo.find('+', pos);
        const std::string_view piece =
            combo.substr(pos, sep == std::string_view::npos ? std::string_view::npos : sep - pos);
        if (count == tokens.size()) {
            return std::nullopt;  // 段数超上限：必然含重复修饰键或畸形输入。
        }
        tokens[count++] = piece;
        if (sep == std::string_view::npos) {
            break;
        }
        pos = sep + 1;
    }
    if (count < 2) {
        return std::nullopt;  // 至少「一修饰键 + 一主键」。
    }
    HotkeyCombo parsed;
    unsigned seen = 0;
    for (std::size_t i = 0; i + 1 < count; ++i) {
        const std::string token = normalize_token(tokens[i]);
        const unsigned bit = modifier_from_token(token);
        if (bit == 0 || (seen & bit) != 0) {
            return std::nullopt;  // 非修饰键 token（含主键前置）或重复修饰键。
        }
        seen |= bit;
    }
    const std::optional<HotkeyKey> key = key_from_token(normalize_token(tokens[count - 1]));
    if (!key.has_value()) {
        return std::nullopt;
    }
    parsed.modifiers = seen;
    parsed.key = *key;
    return parsed;
}

std::string_view hotkey_key_name(HotkeyKey key) noexcept {
    const unsigned char ordinal = static_cast<unsigned char>(key);
    static constexpr std::array<std::string_view, 26> kLetters{
        "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
        "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"};
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::A) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::Z)) {
        return kLetters[ordinal - static_cast<unsigned char>(HotkeyKey::A)];
    }
    static constexpr std::array<std::string_view, 10> kDigits{"0", "1", "2", "3", "4",
                                                              "5", "6", "7", "8", "9"};
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::D0) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::D9)) {
        return kDigits[ordinal - static_cast<unsigned char>(HotkeyKey::D0)];
    }
    static constexpr std::array<std::string_view, 24> kFn{
        "F1",  "F2",  "F3",  "F4",  "F5",  "F6",  "F7",  "F8",  "F9",  "F10", "F11", "F12",
        "F13", "F14", "F15", "F16", "F17", "F18", "F19", "F20", "F21", "F22", "F23", "F24"};
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::F1) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::F24)) {
        return kFn[ordinal - static_cast<unsigned char>(HotkeyKey::F1)];
    }
    switch (key) {
        case HotkeyKey::Space:
            return "Space";
        case HotkeyKey::Enter:
            return "Enter";
        case HotkeyKey::Tab:
            return "Tab";
        case HotkeyKey::Escape:
            return "Esc";
        case HotkeyKey::Left:
            return "Left";
        case HotkeyKey::Right:
            return "Right";
        case HotkeyKey::Up:
            return "Up";
        case HotkeyKey::Down:
            return "Down";
        default:
            return "";
    }
}

std::string_view hotkey_modifier_name(unsigned modifier) noexcept {
    switch (modifier) {
        case kHotkeyModCtrl:
            return "Ctrl";
        case kHotkeyModAlt:
            return "Alt";
        case kHotkeyModShift:
            return "Shift";
        case kHotkeyModSuper:
            return "Super";
        default:
            return "";
    }
}

std::string format_hotkey_combo(HotkeyCombo combo) {
    std::string out;
    static constexpr std::array<unsigned, 4> kOrder{kHotkeyModCtrl, kHotkeyModAlt, kHotkeyModShift,
                                                    kHotkeyModSuper};
    for (const unsigned bit : kOrder) {
        if ((combo.modifiers & bit) != 0) {
            if (!out.empty()) {
                out.push_back('+');
            }
            out.append(hotkey_modifier_name(bit));
        }
    }
    if (!out.empty()) {
        out.push_back('+');
    }
    out.append(hotkey_key_name(combo.key));
    return out;
}

}  // namespace fns::kernel
