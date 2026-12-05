// X11 全局快捷键实现：XGrabKey 被动抓取 + GDK 全局事件过滤（口径见头注释）。
#include "x11_hotkey_gtk.h"

#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <gdk/gdkx.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

#include "fns/kernel/hotkey.h"

namespace fns::kernel::gtk_detail {
namespace {

// 修饰键 → X11 状态位（Alt 即 Mod1，Super 即 Mod4）。
constexpr unsigned kRelevantMods =
    ShiftMask | LockMask | ControlMask | Mod1Mask | Mod2Mask | Mod4Mask | ButtonMotionMask;
constexpr std::array<unsigned, 4> kVariantMasks{0u, static_cast<unsigned>(LockMask),
                                                static_cast<unsigned>(Mod2Mask),
                                                static_cast<unsigned>(LockMask | Mod2Mask)};

unsigned x11_mods(unsigned modifiers) {
    unsigned mods = 0;
    if ((modifiers & kHotkeyModShift) != 0) {
        mods |= ShiftMask;
    }
    if ((modifiers & kHotkeyModCtrl) != 0) {
        mods |= ControlMask;
    }
    if ((modifiers & kHotkeyModAlt) != 0) {
        mods |= Mod1Mask;
    }
    if ((modifiers & kHotkeyModSuper) != 0) {
        mods |= Mod4Mask;
    }
    return mods;
}

// 主键 → X11 keysym 名（keysymdef 规范拼写）。
const char* keysym_name(HotkeyKey key, char* scratch) {
    const unsigned char ordinal = static_cast<unsigned char>(key);
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::A) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::Z)) {
        scratch[0] = static_cast<char>('A' + (ordinal - static_cast<unsigned char>(HotkeyKey::A)));
        scratch[1] = '\0';
        return scratch;
    }
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::D0) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::D9)) {
        scratch[0] = static_cast<char>('0' + (ordinal - static_cast<unsigned char>(HotkeyKey::D0)));
        scratch[1] = '\0';
        return scratch;
    }
    if (ordinal >= static_cast<unsigned char>(HotkeyKey::F1) &&
        ordinal <= static_cast<unsigned char>(HotkeyKey::F24)) {
        std::snprintf(scratch, 8, "F%d", 1 + (ordinal - static_cast<unsigned char>(HotkeyKey::F1)));
        return scratch;
    }
    switch (key) {
        case HotkeyKey::Space:
            return "space";
        case HotkeyKey::Enter:
            return "Return";
        case HotkeyKey::Tab:
            return "Tab";
        case HotkeyKey::Escape:
            return "Escape";
        case HotkeyKey::Left:
            return "Left";
        case HotkeyKey::Right:
            return "Right";
        case HotkeyKey::Up:
            return "Up";
        case HotkeyKey::Down:
            return "Down";
        default:
            return nullptr;
    }
}

// BadAccess 收集：GDK 自持 X 错误处理器，必须链式转发（BadAccess 本方消化，
// 其余交回 GDK），注册窗口结束后还原。
bool g_grab_bad_access = false;
XErrorHandler g_previous_error_handler = nullptr;

int collect_grab_error(Display* display, XErrorEvent* event) {
    if (event->error_code == BadAccess) {
        g_grab_bad_access = true;
        return 0;
    }
    if (g_previous_error_handler != nullptr) {
        return g_previous_error_handler(display, event);
    }
    return 0;
}

}  // namespace

X11HotkeyManager::X11HotkeyManager() {
    GdkDisplay* gdpy = gdk_display_get_default();
    // Wayland 会话（或非 X11 后端）：无全局抓取机制，保持不支持。
    if (gdpy == nullptr || !GDK_IS_X11_DISPLAY(gdpy)) {
        return;
    }
    display_ = GDK_DISPLAY_XDISPLAY(gdpy);
    GdkWindow* root = gdk_get_default_root_window();
    if (root == nullptr) {
        display_ = nullptr;
        return;
    }
    root_ = GDK_WINDOW_XID(root);
}

X11HotkeyManager::~X11HotkeyManager() {
    if (display_ != nullptr) {
        for (const Entry& entry : entries_) {
            ungrab_variants(entry.keycode, entry.mods);
        }
        if (filter_added_) {
            gdk_window_remove_filter(nullptr, &X11HotkeyManager::on_gdk_event, this);
        }
        if (mask_saved_) {
            XSelectInput(display_, root_, original_mask_);
        }
        XSync(display_, False);
    }
}

Status X11HotkeyManager::register_hotkey(std::string_view id, std::string_view combo,
                                         std::function<void()> on_hit) {
    if (display_ == nullptr) {
        return Status::NotSupported;
    }
    if (id.empty()) {
        return Status::InvalidArgument;
    }
    const auto parsed = parse_hotkey_combo(combo);
    if (!parsed.has_value()) {
        return Status::InvalidArgument;
    }
    char scratch[8] = {};
    const char* name = keysym_name(parsed->key, scratch);
    const KeySym keysym = name != nullptr ? XStringToKeysym(name) : NoSymbol;
    const KeyCode keycode =
        keysym != NoSymbol ? XKeysymToKeycode(display_, keysym) : static_cast<KeyCode>(0);
    if (keycode == 0) {
        return Status::NotSupported;  // 本键盘布局无该键。
    }
    if (!ensure_listening()) {
        return Status::Failed;
    }
    const unsigned mods = x11_mods(parsed->modifiers);
    // 重复 id＝替换：先卸旧键与表项。
    std::erase_if(entries_, [&](const Entry& entry) {
        if (entry.id != id) {
            return false;
        }
        ungrab_variants(entry.keycode, entry.mods);
        return true;
    });
    if (!grab_variants(keycode, mods)) {
        return Status::Conflict;  // 任一变体 BadAccess：他端已抢占，已整体回滚。
    }
    entries_.push_back(
        Entry{std::string(id), format_hotkey_combo(*parsed), keycode, mods, std::move(on_hit)});
    return Status::Ok;
}

bool X11HotkeyManager::unregister_hotkey(std::string_view id) {
    const std::size_t before = entries_.size();
    std::erase_if(entries_, [&](const Entry& entry) {
        if (entry.id != id) {
            return false;
        }
        if (display_ != nullptr) {
            ungrab_variants(entry.keycode, entry.mods);
        }
        return true;
    });
    return entries_.size() != before;
}

bool X11HotkeyManager::ensure_listening() {
    if (filter_added_) {
        return true;
    }
    if (!mask_saved_) {
        XWindowAttributes attributes = {};
        if (XGetWindowAttributes(display_, root_, &attributes) == 0) {
            return false;
        }
        original_mask_ = attributes.your_event_mask;
        mask_saved_ = true;
    }
    XSelectInput(display_, root_, original_mask_ | KeyPressMask | KeyReleaseMask);
    gdk_window_add_filter(nullptr, &X11HotkeyManager::on_gdk_event, this);
    filter_added_ = true;
    return true;
}

bool X11HotkeyManager::grab_variants(KeyCode keycode, unsigned mods) {
    g_grab_bad_access = false;
    g_previous_error_handler = XSetErrorHandler(&collect_grab_error);
    std::size_t grabbed = 0;
    for (const unsigned variant : kVariantMasks) {
        XGrabKey(display_, static_cast<int>(keycode), mods | variant, root_, True, GrabModeAsync,
                 GrabModeAsync);
        XSync(display_, False);  // 同步点：BadAccess 归属本轮抓取。
        if (g_grab_bad_access) {
            break;
        }
        ++grabbed;
    }
    XSetErrorHandler(g_previous_error_handler);
    g_previous_error_handler = nullptr;
    if (grabbed == kVariantMasks.size()) {
        return true;
    }
    for (std::size_t i = 0; i < grabbed; ++i) {
        XUngrabKey(display_, static_cast<int>(keycode), mods | kVariantMasks[i], root_);
    }
    XSync(display_, False);
    return false;
}

void X11HotkeyManager::ungrab_variants(KeyCode keycode, unsigned mods) {
    for (const unsigned variant : kVariantMasks) {
        XUngrabKey(display_, static_cast<int>(keycode), mods | variant, root_);
    }
}

void X11HotkeyManager::on_key_event(XKeyEvent* key) {
    if (key->keycode >= pressed_.size()) {
        return;
    }
    if (key->type == KeyRelease) {
        pressed_[key->keycode] = false;
        return;
    }
    if (key->type != KeyPress) {
        return;
    }
    // 去重：X11 的 auto-repeat 表现为同 keycode 连续 KeyPress，无标志位；
    // 上一个 KeyPress 未见 KeyRelease 即判为重复。
    if (pressed_[key->keycode]) {
        return;
    }
    pressed_[key->keycode] = true;
    const unsigned state = key->state & kRelevantMods & ~LockMask & ~Mod2Mask;
    for (const Entry& entry : entries_) {
        if (entry.keycode == key->keycode && entry.mods == state && entry.on_hit) {
            entry.on_hit();
        }
    }
}

GdkFilterReturn X11HotkeyManager::on_gdk_event(GdkXEvent* xevent, GdkEvent* event, gpointer data) {
    (void)event;
    auto* self = static_cast<X11HotkeyManager*>(data);
    if (self == nullptr || xevent == nullptr) {
        return GDK_FILTER_CONTINUE;
    }
    XEvent* x = static_cast<XEvent*>(xevent);
    if (x->xany.type == KeyPress || x->xany.type == KeyRelease) {
        self->on_key_event(&x->xkey);
    }
    return GDK_FILTER_CONTINUE;
}

}  // namespace fns::kernel::gtk_detail
