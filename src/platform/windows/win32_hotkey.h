#pragma once

// Win32 全局快捷键（#8 WP1）：消息专用（message-only）宿主窗口承接 WM_HOTKEY。
// 独立于托盘 sink（win32_system.cpp）与主窗口过程，注册表与生命周期自持。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/status.h"

namespace fns::kernel::win32_detail {

class HotkeyHub {
   public:
    HotkeyHub();
    ~HotkeyHub();

    HotkeyHub(const HotkeyHub&) = delete;
    HotkeyHub& operator=(const HotkeyHub&) = delete;

    // 宿主窗口创建成功即支持（RegisterHotKey 无前置权限要求）。
    bool supported() const noexcept { return sink_ != nullptr; }

    // combo 由内核侧同一 parse_hotkey_combo 归一（此处再解析取规范编码）。
    // 重复 id＝替换；被其他进程占用 → Status::Conflict。on_hit 在
    // WM_HOTKEY 分发现场同步调用（宿主窗口线程），闭包方须自行保持轻量。
    Status register_hotkey(std::string_view id, std::string_view combo,
                           std::function<void()> on_hit);
    bool unregister_hotkey(std::string_view id);

    // 宿主窗口过程（HWND_MESSAGE 专用类 "FenestraHotkeySink"）。
    static LRESULT CALLBACK sink_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);

   private:
    struct Entry {
        std::string id;
        std::string combo;
        int native_id = 0;
        std::function<void()> on_hit;
    };

    void handle_hotkey(WPARAM wparam);
    bool grab(const std::string& id, const std::string& combo, UINT mods, UINT vk, int native_id,
              std::function<void()> on_hit);
    void release(const Entry& entry);
    // 从表中移除并注销平台登记；返回是否存在该 id。
    bool drop(std::string_view id);

    std::vector<Entry> entries_;
    HWND sink_ = nullptr;
    int next_native_id_ = 0x4800;  // 避开常用 id 区段，进程内唯一即可。
};

}  // namespace fns::kernel::win32_detail
