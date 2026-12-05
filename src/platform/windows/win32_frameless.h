#pragma once

// Win32 无边框/透明辅助（#8 WP4）：从 win32_window.h 拆出以守 500 行闸门，
// 模式同 x11_window.h 抽出先例。定义在 win32_frameless.cpp（仅经
// win32_window.h 包含后可编译，见该 cpp 注释）；本头只依赖公开 kernel 面。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>

#include <vector>

#include "fns/kernel/status.h"
#include "fns/kernel/window.h"
#include "fns/kernel/window_frameless.h"

namespace fns::kernel::win32_detail {

class Win32Window;

// DWM 合成可用性（透明窗前置）：动态解析 dwmapi（链接姿势同 enable_dpi_awareness
// 先例）。老系统/RDP 会话常为关闭——transparent 此时不套 WS_EX_LAYERED，
// 不透明回落（可观察、不崩，§3.4 分档契约）。
bool dwm_composition_enabled();

// WM_NCHITTEST 无边框命中：屏坐标→客户区坐标后走共用纯函数（拖拽区＝HTCAPTION
// 让 DefWindowProc 完成拖动/吸附；缩放条＝八向 HT* 码）。非无边框窗口返回 0
// （DefWindowProc 默认），调用方 fallthrough。
LRESULT frameless_nc_hit_test(Win32Window* self, HWND hwnd, LPARAM lparam);

// 建窗样式的 WP4 半段：frameless＝WS_POPUP 基座按需保留 WS_THICKFRAME；
// transparent 且 DWM 在位＝WS_EX_LAYERED。返回 (style, ex_style) 与透明是否
// 实际生效（out 参数）；默认 options＝与今日逐字节一致。
struct FramelessStyleBits {
    DWORD style = 0;
    DWORD ex_style = 0;
    bool frameless_applied = false;
    bool layered_applied = false;
};
FramelessStyleBits frameless_style_bits(const WindowOptions& options);

// layered 基座落位（alpha=255＝通道开启、呈现仍由内容决定）；失败保持
// 不透明回落。返回是否生效。
bool apply_layered_base(HWND hwnd);

// start_drag＝SC_MOVE 模态环（等价按住标题栏，光标自取）。
Status post_move_loop(HWND hwnd);

}  // namespace fns::kernel::win32_detail
