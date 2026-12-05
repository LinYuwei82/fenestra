#pragma once

// X11 全局快捷键（#8 WP1）：root 窗口 XGrabKey 被动抓取 + GDK 全局事件过滤。
// 设计口径：
// - Wayland 会话（GDK 非 X11 display）无全局抓取机制，supported() 为 false；
// - 每个组合对 4 个修饰键变体（裸 / LockMask / Mod2Mask / 两者）各抓一次，
//   屏蔽大小写与数字键盘状态差异；任一变体 BadAccess＝他端已抢占 →
//   Status::Conflict（整组回滚，不半注册）；
// - 根窗口事件掩码与 GDK 既有掩码取并集（不覆盖 GDK 的选择）；
// - 自动重复（KeyPress 且键已按下）在过滤内去抖，重复不触发；
// - on_hit 在 GDK 事件分发现场（UI 线程）直调，闭包方须非阻塞。
#include "fns/kernel/status.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>  // 其 extern Status 原型依赖 Xlib 宏：先吃守卫再解除。
#include <gdk/gdk.h>
// Xlib.h 末尾 #define Status int，会吞掉 fns::kernel::Status 里的 Status 记号
// （CI@ubuntu 级联实证）。本 TU 内 X11 头自此全部吃守卫，undef 后裸 Status
// 恢复指 fns::kernel::Status；后续 TU 若再拉 X11（gdkx.h→Xlib/Xutil 守卫已设）
// 不受影响。
#undef Status
#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel::gtk_detail {

class X11HotkeyManager {
   public:
    X11HotkeyManager();
    ~X11HotkeyManager();

    X11HotkeyManager(const X11HotkeyManager&) = delete;
    X11HotkeyManager& operator=(const X11HotkeyManager&) = delete;

    bool supported() const noexcept { return display_ != nullptr; }

    // 重复 id＝替换（先卸后装）。BadAccess → Conflict 且无残留。
    Status register_hotkey(std::string_view id, std::string_view combo,
                           std::function<void()> on_hit);
    bool unregister_hotkey(std::string_view id);

   private:
    struct Entry {
        std::string id;
        std::string combo;
        KeyCode keycode = 0;
        unsigned mods = 0;  // 不含 Lock/Mod2；匹配时同样剥除比对。
        std::function<void()> on_hit;
    };

    static GdkFilterReturn on_gdk_event(GdkXEvent* xevent, GdkEvent* event, gpointer data);
    void on_key_event(XKeyEvent* key);
    // 抓取 4 个修饰键变体；任一 BadAccess 回滚已成功的变体。
    bool grab_variants(KeyCode keycode, unsigned mods);
    void ungrab_variants(KeyCode keycode, unsigned mods);
    // 首次注册时并入根窗口 KeyPress/KeyRelease 选择并挂 GDK 全局过滤。
    bool ensure_listening();

    Display* display_ = nullptr;
    ::Window root_ = 0;  // Xlib Window：必须限定，命名空间内 fns::kernel::Window 遮蔽。
    long original_mask_ = 0;
    bool mask_saved_ = false;
    bool filter_added_ = false;
    std::vector<Entry> entries_;
    std::array<bool, 256> pressed_{};  // keycode 去重（auto-repeat 抑制）。
};

}  // namespace fns::kernel::gtk_detail
