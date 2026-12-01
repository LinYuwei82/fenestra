#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace fns::kernel::win32_detail {

// 每显示器 DPI 感知（Win10 1703+）：在创建窗口前调用，避免位图拉伸。
// 通过动态解析避免在缺少该导出的旧系统上加载失败。
inline void enable_dpi_awareness() {
#if defined(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
    using SetDpiContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr) {
        return;
    }
    const auto set_context =
        reinterpret_cast<SetDpiContextFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (set_context != nullptr) {
        (void)set_context(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
#else
    (void)SetProcessDPIAware();
#endif
}

}  // namespace fns::kernel::win32_detail
