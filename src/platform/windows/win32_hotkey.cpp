#include "win32_hotkey.h"

#include <utility>

#include "fns/kernel/hotkey.h"

namespace fns::kernel::win32_detail {
namespace {

constexpr wchar_t kHotkeySinkClass[] = L"FenestraHotkeySink";

// 修饰键与主键的 Win32 编码映射（口径见 fns/kernel/hotkey.h 语法注释）。
UINT native_mods(unsigned modifiers) {
    UINT mods = 0;
    if ((modifiers & kHotkeyModCtrl) != 0) {
        mods |= MOD_CONTROL;
    }
    if ((modifiers & kHotkeyModAlt) != 0) {
        mods |= MOD_ALT;
    }
    if ((modifiers & kHotkeyModShift) != 0) {
        mods |= MOD_SHIFT;
    }
    if ((modifiers & kHotkeyModSuper) != 0) {
        mods |= MOD_WIN;
    }
    return mods;
}

// 主键 → 虚拟键码；不可映射返回 0（枚举全集内理论不可达）。
UINT native_vk(HotkeyKey key) {
    const unsigned char ordinal = static_cast<unsigned char>(key);
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::A) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::Z)) {
        return static_cast<UINT>('A') + (ordinal - static_cast<unsigned char>(HotkeyKey::A));
    }
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::D0) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::D9)) {
        return static_cast<UINT>('0') + (ordinal - static_cast<unsigned char>(HotkeyKey::D0));
    }
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::F1) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::F24)) {
        // VK_F1 = 0x70，连排到 F24。
        return 0x70u + (ordinal - static_cast<unsigned char>(HotkeyKey::F1));
    }
    switch (key) {
        case HotkeyKey::Space:
            return VK_SPACE;
        case HotkeyKey::Enter:
            return VK_RETURN;
        case HotkeyKey::Tab:
            return VK_TAB;
        case HotkeyKey::Escape:
            return VK_ESCAPE;
        case HotkeyKey::Left:
            return VK_LEFT;
        case HotkeyKey::Right:
            return VK_RIGHT;
        case HotkeyKey::Up:
            return VK_UP;
        case HotkeyKey::Down:
            return VK_DOWN;
        default:
            return 0;
    }
}

bool register_sink_class() {
    if (GetClassInfoExW(GetModuleHandleW(nullptr), kHotkeySinkClass, nullptr)) {
        return true;
    }
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &HotkeyHub::sink_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kHotkeySinkClass;
    return RegisterClassExW(&wc) != 0;
}

}  // namespace

HotkeyHub::HotkeyHub() {
    if (!register_sink_class()) {
        return;
    }
    sink_ = CreateWindowExW(0, kHotkeySinkClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                            GetModuleHandleW(nullptr), this);
}

HotkeyHub::~HotkeyHub() {
    while (!entries_.empty()) {
        drop(entries_.back().id);
    }
    if (sink_ != nullptr) {
        DestroyWindow(sink_);
        sink_ = nullptr;
    }
}

Status HotkeyHub::register_hotkey(std::string_view id, std::string_view combo,
                                  std::function<void()> on_hit) {
    if (sink_ == nullptr) {
        return Status::Failed;
    }
    if (id.empty()) {
        return Status::InvalidArgument;
    }
    const auto parsed = parse_hotkey_combo(combo);
    if (!parsed.has_value()) {
        return Status::InvalidArgument;
    }
    const UINT vk = native_vk(parsed->key);
    if (vk == 0) {
        return Status::InvalidArgument;
    }
    // 重复 id＝替换：先卸旧再装新（native id 不复用，命中定位以 id 为准）。
    drop(id);
    if (!grab(std::string(id), format_hotkey_combo(*parsed), native_mods(parsed->modifiers), vk,
              next_native_id_++, std::move(on_hit))) {
        return GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED ? Status::Conflict
                                                                 : Status::Failed;
    }
    return Status::Ok;
}

bool HotkeyHub::unregister_hotkey(std::string_view id) { return drop(id); }

bool HotkeyHub::grab(const std::string& id, const std::string& combo, UINT mods, UINT vk,
                     int native_id, std::function<void()> on_hit) {
    if (!RegisterHotKey(sink_, native_id, mods, vk)) {
        return false;
    }
    entries_.push_back(Entry{id, combo, native_id, std::move(on_hit)});
    return true;
}

void HotkeyHub::release(const Entry& entry) {
    if (sink_ != nullptr) {
        UnregisterHotKey(sink_, entry.native_id);
    }
}

bool HotkeyHub::drop(std::string_view id) {
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].id != id) {
            continue;
        }
        release(entries_[i]);
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    return false;
}

void HotkeyHub::handle_hotkey(WPARAM wparam) {
    for (const Entry& entry : entries_) {
        if (entry.native_id == static_cast<int>(wparam) && entry.on_hit) {
            // 直透语义：系统重复触发即重复回调（Win 不吞 auto-repeat）；
            // 线程切换与去抖由 Runtime 派发闭包负责，此处必须立即返回。
            entry.on_hit();
            return;
        }
    }
}

LRESULT CALLBACK HotkeyHub::sink_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
    auto* self = reinterpret_cast<HotkeyHub*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_HOTKEY && self != nullptr) {
        self->handle_hotkey(wparam);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace fns::kernel::win32_detail
