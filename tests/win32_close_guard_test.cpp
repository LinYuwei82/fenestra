// Windows 关闭拦截（狗粮 #19）：用真实 WM_CLOSE 消息驱动 Win32Window 的
// 悬置/放行语义。纯消息机制，无交互桌面（会话 0）可跑，不带 gui 标签。
#include "platform/windows/win32_window.h"

#include <cstdio>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// 建一个真实顶层窗口并回填句柄；栈上对象随作用域析构。
fns::kernel::win32_detail::Win32Window* make_window(fns::kernel::win32_detail::Win32Window& window,
                                                    const char* title) {
    fns::kernel::WindowOptions options;
    options.title = title;
    options.width = 320;
    options.height = 200;
    const HWND hwnd = fns::kernel::win32_detail::create_top_level_window(options, window);
    CHECK(hwnd != nullptr);
    window.attach(hwnd);
    window.show();
    return &window;
}

// 用户原生关闭（标题栏 X / Alt+F4 都落到 WM_CLOSE）。
void send_close(HWND hwnd) { SendMessageW(hwnd, WM_CLOSE, 0, 0); }

void check_unarmed_closes_directly() {
    fns::kernel::win32_detail::Win32Window window;
    make_window(window, "close_guard_unarmed");
    const HWND hwnd = window.hwnd();

    // 未 armed：WM_CLOSE 直接销毁，行为与拦截功能引入前完全一致。
    send_close(hwnd);
    CHECK(!window.is_open());
    CHECK(window.hwnd() == nullptr);
}

void check_armed_defers_and_close_confirms() {
    fns::kernel::win32_detail::Win32Window window;
    make_window(window, "close_guard_armed");
    const HWND hwnd = window.hwnd();

    int requests = 0;
    window.set_close_request_handler([&requests] { ++requests; });

    // armed：用户关闭被悬置，handler 触发一次，窗口保持打开。
    send_close(hwnd);
    CHECK(requests == 1);
    CHECK(window.is_open());
    CHECK(window.hwnd() != nullptr);

    // 再次用户关闭：可重复悬置（前端确认框期间用户再点 X 是真实场景）。
    send_close(hwnd);
    CHECK(requests == 2);
    CHECK(window.is_open());

    // 程序化 close()：绕过拦截完成关闭，handler 不再触发。
    window.close();
    CHECK(requests == 2);
    CHECK(!window.is_open());
    CHECK(window.hwnd() == nullptr);
}

void check_disarm_restores_direct_close() {
    fns::kernel::win32_detail::Win32Window window;
    make_window(window, "close_guard_disarm");
    const HWND hwnd = window.hwnd();

    int requests = 0;
    window.set_close_request_handler([&requests] { ++requests; });
    // 传空 handler 解除拦截。
    window.set_close_request_handler(nullptr);

    send_close(hwnd);
    CHECK(requests == 0);
    CHECK(!window.is_open());
}

}  // namespace

int main() {
    CHECK(fns::kernel::win32_detail::register_window_class());

    check_unarmed_closes_directly();
    check_armed_defers_and_close_confirms();
    check_disarm_restores_direct_close();

    std::printf("win32_close_guard_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
