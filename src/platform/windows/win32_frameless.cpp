// Win32 无边框/透明辅助实现（契约见 win32_frameless.h）。本 TU 必须先包含
// win32_window.h：frameless_nc_hit_test 访问 Win32Window 公开成员，两阶段
// 查找的实例化点在完整类型可见处。
#include "win32_frameless.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>  // GET_X_LPARAM/GET_Y_LPARAM（WM_NCHITTEST 解码）。

#include "win32_window.h"

namespace fns::kernel::win32_detail {

bool dwm_composition_enabled() {
    using DwmIsCompositionEnabledFn = HRESULT(WINAPI*)(BOOL*);
    static const DwmIsCompositionEnabledFn fn = [] {
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (dwm == nullptr) {
            return static_cast<DwmIsCompositionEnabledFn>(nullptr);
        }
        return reinterpret_cast<DwmIsCompositionEnabledFn>(
            GetProcAddress(dwm, "DwmIsCompositionEnabled"));
    }();
    BOOL enabled = FALSE;
    return fn != nullptr && SUCCEEDED(fn(&enabled)) && enabled != FALSE;
}

LRESULT frameless_nc_hit_test(Win32Window* self, HWND hwnd, LPARAM lparam) {
    if (self == nullptr || !self->frameless()) {
        return 0;
    }
    const POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    POINT client_pt = pt;
    ScreenToClient(hwnd, &client_pt);
    RECT client{};
    GetClientRect(hwnd, &client);
    const int border = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
    const FramelessHit hit =
        hit_test_frameless(static_cast<int>(client.right), static_cast<int>(client.bottom), border,
                           self->drag_regions(), client_pt.x, client_pt.y);
    switch (hit) {
        case FramelessHit::Drag:
            return HTCAPTION;
        case FramelessHit::ResizeLeft:
            return HTLEFT;
        case FramelessHit::ResizeRight:
            return HTRIGHT;
        case FramelessHit::ResizeTop:
            return HTTOP;
        case FramelessHit::ResizeBottom:
            return HTBOTTOM;
        case FramelessHit::ResizeTopLeft:
            return HTTOPLEFT;
        case FramelessHit::ResizeTopRight:
            return HTTOPRIGHT;
        case FramelessHit::ResizeBottomLeft:
            return HTBOTTOMLEFT;
        case FramelessHit::ResizeBottomRight:
            return HTBOTTOMRIGHT;
        case FramelessHit::Client:
            break;
    }
    return 0;
}

FramelessStyleBits frameless_style_bits(const WindowOptions& options) {
    FramelessStyleBits bits;
    bits.style = WS_OVERLAPPEDWINDOW;
    if (!options.resizable) {
        bits.style &= ~static_cast<DWORD>(WS_THICKFRAME | WS_MAXIMIZEBOX);
    }
    // 无边框（WP4）：WS_POPUP 基座＋按需保留 WS_THICKFRAME（resizable 时缩放
    // 条仍由 WM_NCHITTEST 驱动）；不保留 WS_CAPTION——拖动全归拖拽区判据。
    if (options.frameless) {
        bits.style = WS_POPUP | WS_CLIPCHILDREN | (bits.style & WS_THICKFRAME);
        bits.frameless_applied = true;
    }
    // 透明（WP4）：DWM 合成开启才套 WS_EX_LAYERED；无 DWM/RDP 不透明回落。
    if (options.transparent && dwm_composition_enabled()) {
        bits.ex_style = WS_EX_LAYERED;
        bits.layered_applied = true;
    }
    return bits;
}

bool apply_layered_base(HWND hwnd) {
    // 全 alpha layered＝呈现保持不透明，通道已开供 WebView 合成透明内容；
    // 失败不致命（如实保持不透明回落）。
    return SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA) != FALSE;
}

Status post_move_loop(HWND hwnd) {
    // 等价按住标题栏拖动：SC_MOVE 模态环自取光标位置，前端无需坐标。
    SendMessageW(hwnd, WM_SYSCOMMAND, SC_MOVE | 0x0002, 0);
    return Status::Ok;
}

}  // namespace fns::kernel::win32_detail
