// fenestra#22 桌面档复现件（仅远端隔离目录构建，不入库）。
// 判据：race/noclose 两模式 actor（非 UI）线程 runtime.quit() → run() 自然返回
// exit code 0；驱动侧零 kill 兜底（PS watchdog 判 NATURAL/HANG）。
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <semaphore>
#include <string>
#include <thread>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace {

constexpr wchar_t kAboutTitle[] = L"\u5173\u4E8E F22";  // "关于 F22"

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
        std::printf("DETAIL about-owned hwnd=%p\n", static_cast<void*>(hwnd));
    }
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

}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "noclose";
    std::printf("F22-WP begin mode=%s pid=%lu\n", mode.c_str(), GetCurrentProcessId());
    std::fflush(stdout);

    fns::kernel::RuntimeConfig config;
    config.window.title = "F22 Main";
    config.window.width = 1024;
    config.window.height = 720;
    config.start_url.clear();
    config.app_id = "fns22wp";
    config.about.brand.product_name = "F22";
    config.about.app_version = "0.0-wp22";

    fns::kernel::Runtime runtime(config, fns::kernel::make_win32_platform());
    if (!runtime.initialize()) {
        std::printf("F22-WP initialize failed\n");
        return 1;
    }
    if (runtime.window() != nullptr) {
        runtime.window()->show();
    }

    UiRunner runner{ runtime };
    const bool race = mode == "race";

    std::atomic<bool> keep{ false };
    std::thread worker1;
    std::thread worker2;
    std::thread actor([&] {
        std::this_thread::sleep_for(2500ms);
        runner.ui([&] { DumpWindows("P0-initial", runtime); });

        if (race) {
            // 两线程并发首次打开，worker 存活到 quit 之后：双 about 并存形态下 actor quit。
            auto worker = [&](const char* tag) {
                InvokeAbout(runtime, tag);
                while (!keep.load()) {
                    std::this_thread::sleep_for(50ms);
                }
            };
            worker1 = std::thread(worker, "P1-thread1");
            worker2 = std::thread(worker, "P1-thread2");
            std::this_thread::sleep_for(1500ms);
            runner.ui([&] { DumpWindows("P1-race-two-open", runtime); });
        } else {
            // 单 about 窗常驻（不关闭）形态下 actor quit。
            runner.ui([&] { InvokeAbout(runtime, "P1-open"); });
            std::this_thread::sleep_for(1200ms);
            runner.ui([&] { DumpWindows("P1-single-open", runtime); });
        }

        std::printf("QUIT-BEGIN\n");
        std::fflush(stdout);
        runtime.quit();  // actor＝非 UI 线程直调
        std::printf("QUIT-CALLED\n");
        std::fflush(stdout);
        keep.store(true);
        std::printf("ACTOR-DONE\n");
        std::fflush(stdout);
    });

    const int rc = runtime.run();
    std::printf("RUN-RETURN rc=%d\n", rc);
    std::fflush(stdout);
    if (worker1.joinable()) {
        worker1.join();
    }
    if (worker2.joinable()) {
        worker2.join();
    }
    actor.join();
    std::printf("F22-WP end rc=%d\n", rc);
    std::fflush(stdout);
    return rc;
}
