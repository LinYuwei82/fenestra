// fenestra#18 复现取证程序（仅远端隔离目录构建，不入库）。
// 目标：钉死「关于窗两扇并存」是否可在当前 main 复现；回答 DPI/坐标系归属。
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000009L
#endif
#include <windows.h>
#include <dwmapi.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <semaphore>
#include <string>
#include <thread>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace {

constexpr wchar_t kAboutTitle[] = L"\u5173\u4E8E F18";  // "关于 F18"
constexpr wchar_t kMainTitle[] = L"F18 Main";

using namespace std::chrono_literals;

std::string W(const wchar_t* s) {
    if (s == nullptr) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) {
        WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    }
    return out;
}

const char* AwarenessName(int a) {
    switch (a) {
        case DPI_AWARENESS_UNAWARE: return "UNAWARE";
        case DPI_AWARENESS_SYSTEM_AWARE: return "SYSTEM";
        case DPI_AWARENESS_PER_MONITOR_AWARE: return "PER_MONITOR";
        default: return "?";
    }
}

void DumpWindowDetail(HWND hwnd, const char* tag) {
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    RECT fr{};
    const HRESULT frh =
        DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &fr, sizeof(fr));
    RECT cr{};
    GetClientRect(hwnd, &cr);
    const UINT dpi = GetDpiForWindow(hwnd);
    const int aw = static_cast<int>(
        GetAwarenessFromDpiAwarenessContext(GetWindowDpiAwarenessContext(hwnd)));
    std::printf("DETAIL %s hwnd=%p win=%ldx%ld@(%ld,%ld) dwm=%s %ldx%ld@(%ld,%ld) client=%ldx%ld "
                "dpi=%u awareness=%s\n",
                tag, static_cast<void*>(hwnd), wr.right - wr.left, wr.bottom - wr.top, wr.left,
                wr.top, SUCCEEDED(frh) ? "ok" : "fail", fr.right - fr.left, fr.bottom - fr.top,
                fr.left, fr.top, cr.right - cr.left, cr.bottom - cr.top, dpi, AwarenessName(aw));
}

std::vector<HWND> g_about_windows;  // 仅 DumpWindows 单线程使用

BOOL CALLBACK EnumProc(HWND hwnd, LPARAM) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) {
        return TRUE;
    }
    wchar_t cls[256]{};
    GetClassNameW(hwnd, cls, 255);
    wchar_t title[256]{};
    GetWindowTextW(hwnd, title, 255);
    RECT r{};
    GetWindowRect(hwnd, &r);
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    std::printf("ENUM hwnd=%p vis=%d class=%s title=[%s] rect=%ldx%ld@(%ld,%ld) thick=%d "
                "maxbox=%d minbox=%d\n",
                static_cast<void*>(hwnd), IsWindowVisible(hwnd) ? 1 : 0, W(cls).c_str(),
                W(title).c_str(), r.right - r.left, r.bottom - r.top, r.left, r.top,
                (style & WS_THICKFRAME) != 0, (style & WS_MAXIMIZEBOX) != 0,
                (style & WS_MINIMIZEBOX) != 0);
    if (lstrcmpW(cls, L"FenestraWindow") == 0 && lstrcmpW(title, kAboutTitle) == 0) {
        g_about_windows.push_back(hwnd);
    }
    return TRUE;
}

void DumpWindows(const char* phase, fns::kernel::Runtime& runtime) {
    std::printf("---- PHASE %s window_count=%zu ----\n", phase, runtime.window_count());
    g_about_windows.clear();
    EnumWindows(EnumProc, 0);
    for (HWND hwnd : g_about_windows) {
        DumpWindowDetail(hwnd, "about-owned");
    }
    std::fflush(stdout);
}

void DumpScreen(const char* phase) {
    std::printf("---- SCREEN %s ----\n", phase);
    const int proc_aw =
        static_cast<int>(GetAwarenessFromDpiAwarenessContext(GetDpiAwarenessContextForProcess(GetCurrentProcess())));
    std::printf("PROC is_dpi_aware=%d awareness=%s\n", IsProcessDPIAware() ? 1 : 0,
                AwarenessName(proc_aw));
    HDC dc = GetDC(nullptr);
    const int lp = GetDeviceCaps(dc, LOGPIXELSX);
    const int vw = GetDeviceCaps(dc, DESKTOPHORZRES);
    const int vh = GetDeviceCaps(dc, DESKTOPVERTRES);
    ReleaseDC(nullptr, dc);
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    UINT mdi = 0;
    UINT mdy = 0;
    if (HMODULE sh = LoadLibraryW(L"shcore.dll")) {
        using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        if (auto fn = reinterpret_cast<Fn>(GetProcAddress(sh, "GetDpiForMonitor"))) {
            (void)fn(mon, 0 /* MDT_EFFECTIVE_DPI */, &mdi, &mdy);
        }
        FreeLibrary(sh);
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    std::printf("SCREEN gdi_logpix=%d desktop_phys=%dx%d monitor=%ldx%ld monitor_dpi=%u "
                "work=%ldx%ld@(%ld,%ld)\n",
                lp, vw, vh, mi.rcMonitor.right - mi.rcMonitor.left,
                mi.rcMonitor.bottom - mi.rcMonitor.top, mdi, wa.right - wa.left,
                wa.bottom - wa.top, wa.left, wa.top);
    std::fflush(stdout);
}

// 边缘裁剪假说探针：用极简类直接 CreateWindowExW 到越过工作区右缘的位置，读回真实尺寸。
void ProbeEdgeClamp(const char* phase) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"F18ClampProbe";
        wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        registered = RegisterClassExW(&wc) != 0;
    }
    if (!registered) {
        std::printf("CLAMP %s class_register_failed\n", phase);
        return;
    }
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const int w = 566;
    const int h = 680;
    const int x = wa.right - 100;  // 越过右缘 66px
    HWND hwnd = CreateWindowExW(0, L"F18ClampProbe", L"F18 ClampProbe", WS_OVERLAPPEDWINDOW, x,
                                wa.top + 10, w, h, nullptr, nullptr, GetModuleHandleW(nullptr),
                                nullptr);
    if (hwnd == nullptr) {
        std::printf("CLAMP %s create_failed gle=%lu\n", phase, GetLastError());
        return;
    }
    ShowWindow(hwnd, SW_SHOW);
    Sleep(300);
    std::printf("CLAMP %s requested=%dx%d@(%d,%d)\n", phase, w, h, x, wa.top + 10);
    DumpWindowDetail(hwnd, "clamp-probe");
    DestroyWindow(hwnd);
    std::fflush(stdout);
}

struct UiRunner {
    fns::kernel::Runtime& runtime;
    std::binary_semaphore sem{ 0 };

    void ui(std::function<void()> fn) {
        runtime.platform().post([this, fn = std::move(fn)]() {
            fn();
            sem.release();
        });
        sem.acquire();
    }
};

bool InvokeAbout(fns::kernel::Runtime& runtime, const char* tag) {
    auto result = runtime.commands().invoke("about.open", "");
    if (result) {
        std::printf("INVOKE %s ok\n", tag);
        return true;
    }
    std::printf("INVOKE %s failed code=%d detail=%s\n", tag, static_cast<int>(result.error().code),
                result.error().detail.c_str());
    return false;
}

void CloseAboutByMessage(fns::kernel::Runtime& runtime, const char* tag) {
    HWND hwnd = FindWindowW(nullptr, kAboutTitle);
    if (hwnd == nullptr) {
        std::printf("CLOSE %s about-window-not-found\n", tag);
        return;
    }
    // 复刻用户点 X：WM_CLOSE -> close_request_(已清空) -> DestroyWindow -> WM_DESTROY。
    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    std::printf("CLOSE %s posted hwnd=%p\n", tag, static_cast<void*>(hwnd));
}

}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "cycle";
    std::printf("F18-REPRO begin mode=%s pid=%lu\n", mode.c_str(), GetCurrentProcessId());
    std::fflush(stdout);

    fns::kernel::RuntimeConfig config;
    config.window.title = "F18 Main";
    config.window.width = 1280;
    config.window.height = 800;
    config.start_url.clear();
    config.app_id = "fns18repro";
    config.about.brand.product_name = "F18";
    config.about.app_version = "0.0-repro";

    fns::kernel::Runtime runtime(config, fns::kernel::make_win32_platform());
    if (!runtime.initialize()) {
        std::printf("F18-REPRO initialize failed\n");
        return 1;
    }
    if (runtime.window() != nullptr) {
        runtime.window()->show();
    }

    UiRunner runner{ runtime };
    const bool maximize_main = true;
    const bool skip_close = mode.find("noclose") != std::string::npos;
    const bool race_first = mode.find("race") != std::string::npos;

    std::thread actor([&] {
        std::this_thread::sleep_for(2500ms);
        runner.ui([&] { DumpScreen("P0"); DumpWindows("P0-initial", runtime); });

        // P0.5：两线程并发首次打开——同读空索引即同时建两扇（双并存危险面探针）。
        // 建窗线程存活到 dump 后：线程退出会连带销毁其顶层窗（run6 实证污染点）。
        if (race_first) {
            std::atomic<bool> keep{false};
            auto worker = [&](const char* tag) {
                InvokeAbout(runtime, tag);
                while (!keep.load()) {
                    std::this_thread::sleep_for(50ms);
                }
            };
            std::thread t1(worker, "P0.5-thread1");
            std::thread t2(worker, "P0.5-thread2");
            std::this_thread::sleep_for(1500ms);
            runner.ui([&] { DumpWindows("P0.5-race-first-open", runtime); });
            keep.store(true);
            t1.join();
            t2.join();
            std::this_thread::sleep_for(800ms);  // 等线程窗随退出销毁干净
        } else {
            std::this_thread::sleep_for(1500ms);
        }

        // P1：同一 UI 任务里连续两次 about.open（模拟双击/双触发同线程串行）。
        runner.ui([&] {
            InvokeAbout(runtime, "P1a");
            InvokeAbout(runtime, "P1b");
        });
        std::this_thread::sleep_for(1200ms);
        runner.ui([&] { DumpWindows("P1-double-invoke", runtime); });

        // P2：关窗→重开循环 5 轮，逐轮记录位置（复用索引失效假说 + CW_USEDEFAULT 级联）。
        for (int i = 0; !skip_close && i < 5; ++i) {
            runner.ui([&, i] {
                CloseAboutByMessage(runtime, ("P2-" + std::to_string(i) + "-close").c_str());
            });
            std::this_thread::sleep_for(800ms);
            runner.ui([&, i] { DumpWindows(("P2" + std::to_string(i) + "-closed").c_str(), runtime); });
            runner.ui([&, i] { InvokeAbout(runtime, ("P2-" + std::to_string(i) + "-reopen").c_str()); });
            std::this_thread::sleep_for(1200ms);
            runner.ui([&, i] { DumpWindows(("P2" + std::to_string(i) + "-reopened").c_str(), runtime); });
        }

        // P3：关窗后两线程同时 invoke（直接 Registry 调用，测绕过 exec_on 的并发危险面）。
        if (!skip_close) {
            runner.ui([&] { CloseAboutByMessage(runtime, "P3-pre-close"); });
            std::this_thread::sleep_for(900ms);
        }
        if (race_first) {
            std::atomic<bool> keep{false};
            auto worker = [&](const char* tag) {
                InvokeAbout(runtime, tag);
                while (!keep.load()) {
                    std::this_thread::sleep_for(50ms);
                }
            };
            std::thread t1(worker, "P3-thread1");
            std::thread t2(worker, "P3-thread2");
            std::this_thread::sleep_for(1500ms);
            runner.ui([&] { DumpWindows("P3-race", runtime); });
            keep.store(true);
            t1.join();
            t2.join();
            std::this_thread::sleep_for(800ms);
        } else {
            std::this_thread::sleep_for(1500ms);
            runner.ui([&] { DumpWindows("P3", runtime); });
        }

        // P4：主窗最大化后重开关于页（复刻 G 组形态：主窗占满工作区）。
        if (!skip_close) {
            runner.ui([&] { CloseAboutByMessage(runtime, "P4-pre-close"); });
            std::this_thread::sleep_for(700ms);
        }
        runner.ui([&] {
            if (HWND main_hwnd = FindWindowW(nullptr, kMainTitle)) {
                if (maximize_main) {
                    ShowWindow(main_hwnd, SW_MAXIMIZE);
                }
            }
            InvokeAbout(runtime, "P4-open");
        });
        std::this_thread::sleep_for(1500ms);
        runner.ui([&] {
            DumpScreen("P4");
            DumpWindows("P4-after-maximize", runtime);
        });

        // P5：边缘裁剪假说直接探针（同一物理坐标空间里把窗口放到越缘位置）。
        runner.ui([] { ProbeEdgeClamp("P5"); });

        // 等待外部探针旗标（system-aware PowerShell 对照读数），最长 90s。
        std::printf("WAITFILE begin\n");
        std::fflush(stdout);
        for (int i = 0; i < 180; ++i) {
            if (GetFileAttributesW(L"D:\\fns18\\go.flag") != INVALID_FILE_ATTRIBUTES) {
                break;
            }
            std::this_thread::sleep_for(500ms);
        }
        std::printf("WAITFILE end\n");
        std::fflush(stdout);

        std::this_thread::sleep_for(500ms);
        runtime.quit();
    });

    const int rc = runtime.run();
    actor.join();
    std::printf("F18-REPRO end rc=%d\n", rc);
    std::fflush(stdout);
    return rc;
}
