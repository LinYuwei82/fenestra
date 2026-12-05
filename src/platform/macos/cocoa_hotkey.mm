// Cocoa 全局快捷键实现：会话级 CGEventTap 旁路监听（设计口径见 cocoa_hotkey.h）。
#include "cocoa_hotkey.h"

#include <ApplicationServices/ApplicationServices.h>

#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "fns/kernel/hotkey.h"

namespace fns::kernel::cocoa_detail {
namespace {

// 只比对四个规范修饰键的状态位；CapsLock / Fn / 数值键盘等其余位忽略。
constexpr CGEventFlags kTapModifierMask = kCGEventFlagMaskCommand | kCGEventFlagMaskShift |
                                          kCGEventFlagMaskAlternate | kCGEventFlagMaskControl;

// HotkeyKey → 内置键盘 ANSI 虚拟键码（kVK_*，Apple HIT 键码表）。
// F21-F24 无标准键码，映射失败。
bool native_keycode(HotkeyKey key, CGKeyCode* out) {
    const unsigned char ordinal = static_cast<unsigned char>(key);
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::A) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::Z)) {
        static constexpr CGKeyCode kLetters[26] = {
            0x00 /*A*/, 0x0B /*B*/, 0x08 /*C*/, 0x02 /*D*/, 0x0E /*E*/, 0x03 /*F*/, 0x05 /*G*/,
            0x04 /*H*/, 0x22 /*I*/, 0x26 /*J*/, 0x28 /*K*/, 0x25 /*L*/, 0x2E /*M*/, 0x2D /*N*/,
            0x1F /*O*/, 0x23 /*P*/, 0x0C /*Q*/, 0x0F /*R*/, 0x01 /*S*/, 0x11 /*T*/, 0x20 /*U*/,
            0x09 /*V*/, 0x0D /*W*/, 0x07 /*X*/, 0x10 /*Y*/, 0x06 /*Z*/};
        *out = kLetters[ordinal - static_cast<unsigned char>(HotkeyKey::A)];
        return true;
    }
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::D0) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::D9)) {
        static constexpr CGKeyCode kDigits[10] = {0x1D /*0*/, 0x12 /*1*/, 0x13 /*2*/, 0x14 /*3*/,
                                                  0x15 /*4*/, 0x17 /*5*/, 0x16 /*6*/, 0x1A /*7*/,
                                                  0x1C /*8*/, 0x19 /*9*/};
        *out = kDigits[ordinal - static_cast<unsigned char>(HotkeyKey::D0)];
        return true;
    }
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::F1) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::F20)) {
        static constexpr CGKeyCode kFn[20] = {
            0x7A /*F1*/,  0x78 /*F2*/,  0x63 /*F3*/,  0x76 /*F4*/,  0x60 /*F5*/,
            0x61 /*F6*/,  0x62 /*F7*/,  0x64 /*F8*/,  0x65 /*F9*/,  0x6D /*F10*/,
            0x67 /*F11*/, 0x6F /*F12*/, 0x69 /*F13*/, 0x6B /*F14*/, 0x71 /*F15*/,
            0x6A /*F16*/, 0x40 /*F17*/, 0x4F /*F18*/, 0x50 /*F19*/, 0x5A /*F20*/};
        *out = kFn[ordinal - static_cast<unsigned char>(HotkeyKey::F1)];
        return true;
    }
    switch (key) {
        case HotkeyKey::Space:
            *out = 0x31;
            return true;
        case HotkeyKey::Enter:
            *out = 0x24;
            return true;
        case HotkeyKey::Tab:
            *out = 0x30;
            return true;
        case HotkeyKey::Escape:
            *out = 0x35;
            return true;
        case HotkeyKey::Left:
            *out = 0x7B;
            return true;
        case HotkeyKey::Right:
            *out = 0x7C;
            return true;
        case HotkeyKey::Down:
            *out = 0x7D;
            return true;
        case HotkeyKey::Up:
            *out = 0x7E;
            return true;
        default:
            return false;  // F21-F24：内置键盘无标准键码。
    }
}

CGEventFlags native_flags(unsigned modifiers) {
    CGEventFlags flags = 0;
    if ((modifiers & kHotkeyModCtrl) != 0) {
        flags |= kCGEventFlagMaskControl;
    }
    if ((modifiers & kHotkeyModAlt) != 0) {
        flags |= kCGEventFlagMaskAlternate;
    }
    if ((modifiers & kHotkeyModShift) != 0) {
        flags |= kCGEventFlagMaskShift;
    }
    if ((modifiers & kHotkeyModSuper) != 0) {
        flags |= kCGEventFlagMaskCommand;
    }
    return flags;
}

struct Entry {
    std::string id;
    std::string combo;
    CGKeyCode keycode = 0;
    CGEventFlags flags = 0;
    std::function<void()> on_hit;
};

// 进程级单例：tap 属全局资源，随首个注册挂载、常驻到进程退出。
struct TapState {
    std::mutex mutex;
    std::vector<Entry> entries;
    CFMachPortRef tap = nullptr;
    CFRunLoopSourceRef source = nullptr;
};

TapState g_state;

// 挂到主 runloop：tap 回调在平台 UI 线程派发（Runtime 侧 post 收口同线程
// 直跑，语义与其余后端一致）。要求调用方在 NSApplication run 之前完成
// 注册装配；runloop 未启动时源先排队，随主循环启动生效。
CGEventRef tap_callback(CGEventTapProxy proxy, CGEventType type, CGEventRef event, void* refcon);

bool ensure_tap_locked() {
    if (g_state.tap != nullptr) {
        return true;
    }
    const CGEventMask mask = static_cast<CGEventMask>(1u) << kCGEventKeyDown;
    g_state.tap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap,
                                   kCGEventTapOptionDefault, mask, &tap_callback, nullptr);
    if (g_state.tap == nullptr) {
        return false;
    }
    g_state.source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, g_state.tap, 0);
    if (g_state.source == nullptr) {
        CFRelease(g_state.tap);
        g_state.tap = nullptr;
        return false;
    }
    CFRunLoopAddSource(CFRunLoopGetMain(), g_state.source, kCFRunLoopCommonModes);
    CGEventTapEnable(g_state.tap, true);
    return true;
}

CGEventRef tap_callback(CGEventTapProxy proxy, CGEventType type, CGEventRef event, void* refcon) {
    (void)proxy;
    (void)refcon;
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        std::lock_guard<std::mutex> lock(g_state.mutex);
        if (g_state.tap != nullptr) {
            CGEventTapEnable(g_state.tap, true);
        }
        return event;
    }
    if (type != kCGEventKeyDown) {
        return event;
    }
    // 自动重复过滤：重复键不下发（与 X11 去重口径一致；Win 为系统直透）。
    if (CGEventGetIntegerValueField(event, kCGKeyboardEventAutorepeat) != 0) {
        return event;
    }
    const CGKeyCode code =
        static_cast<CGKeyCode>(CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode));
    const CGEventFlags flags = CGEventGetFlags(event) & kTapModifierMask;
    std::vector<std::function<void()>> hits;
    {
        std::lock_guard<std::mutex> lock(g_state.mutex);
        for (const Entry& entry : g_state.entries) {
            if (entry.keycode == code && entry.flags == flags) {
                hits.push_back(entry.on_hit);
            }
        }
    }
    // 锁外调用：on_hit 为 Runtime 的 post 投递闭包，禁止在回调现场阻塞。
    // 事件原样返回：旁路透传，不吞键。
    for (const auto& on_hit : hits) {
        if (on_hit) {
            on_hit();
        }
    }
    return event;
}

}  // namespace

bool hotkey_supported() { return true; }

Status register_hotkey(std::string_view id, std::string_view combo, std::function<void()> on_hit) {
    if (id.empty()) {
        return Status::InvalidArgument;
    }
    const auto parsed = parse_hotkey_combo(combo);
    if (!parsed.has_value()) {
        return Status::InvalidArgument;
    }
    CGKeyCode keycode = 0;
    if (!native_keycode(parsed->key, &keycode)) {
        return Status::NotSupported;
    }
    // 辅助功能权限是事件注入的前提；未授权明确拒绝，不假成功。
    if (!AXIsProcessTrusted()) {
        return Status::Forbidden;
    }
    const CGEventFlags flags = native_flags(parsed->modifiers);
    const std::string normalized = format_hotkey_combo(*parsed);
    std::lock_guard<std::mutex> lock(g_state.mutex);
    if (!ensure_tap_locked()) {
        return Status::Failed;
    }
    // 同进程同组合重复挂载会双触发，先行拦截（跨进程占用见文件头说明）。
    for (const Entry& entry : g_state.entries) {
        if (entry.id == id) {
            continue;
        }
        if (entry.keycode == keycode && entry.flags == flags) {
            return Status::Conflict;
        }
    }
    std::erase_if(g_state.entries, [&](const Entry& entry) { return entry.id == id; });
    g_state.entries.push_back(
        Entry{std::string(id), normalized, keycode, flags, std::move(on_hit)});
    return Status::Ok;
}

bool unregister_hotkey(std::string_view id) {
    std::lock_guard<std::mutex> lock(g_state.mutex);
    const std::size_t before = g_state.entries.size();
    std::erase_if(g_state.entries, [&](const Entry& entry) { return entry.id == id; });
    return g_state.entries.size() != before;
}

}  // namespace fns::kernel::cocoa_detail
