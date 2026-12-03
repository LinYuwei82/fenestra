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

void check_query_end_session_and_final_close() {
    fns::kernel::win32_detail::Win32Window window;
    make_window(window, "session_guard");
    const HWND hwnd = window.hwnd();

    int queries = 0;
    int ends = 0;
    bool allow_query = true;
    bool last_proceeding = false;
    window.set_close_request_handler([] { std::fprintf(stderr, "unexpected WM_CLOSE defer\n"); });
    window.set_session_end_handler([&](const fns::kernel::SessionEndInfo& info) {
        if (info.phase == fns::kernel::SessionEndPhase::Query) {
            ++queries;
            CHECK(info.source == std::string_view("wm_queryendsession"));
            return allow_query;
        }
        ++ends;
        last_proceeding = info.proceeding;
        return true;
    });

    CHECK(SendMessageW(hwnd, WM_QUERYENDSESSION, 0, ENDSESSION_LOGOFF) != FALSE);
    CHECK(queries == 1);
    allow_query = false;
    CHECK(SendMessageW(hwnd, WM_QUERYENDSESSION, 0, ENDSESSION_LOGOFF) == FALSE);
    CHECK(queries == 2);
    CHECK(SendMessageW(hwnd, WM_QUERYENDSESSION, 0, ENDSESSION_CRITICAL) != FALSE);

    // 系统确认结束：End(TRUE) 只通知；随后的 WM_CLOSE 必须直接销毁，
    // 不能再次进入普通 close_request 悬置。
    SendMessageW(hwnd, WM_ENDSESSION, TRUE, ENDSESSION_LOGOFF);
    CHECK(ends == 1);
    CHECK(last_proceeding);
    send_close(hwnd);
    CHECK(!window.is_open());
    CHECK(ends == 1);
}

void check_end_session_cancel_does_not_force_close() {
    fns::kernel::win32_detail::Win32Window window;
    make_window(window, "session_end_cancelled");
    const HWND hwnd = window.hwnd();
    int close_requests = 0;
    window.set_close_request_handler([&close_requests] { ++close_requests; });
    window.set_session_end_handler([](const fns::kernel::SessionEndInfo&) { return true; });

    // wParam=FALSE 表示本轮会话结束被取消，不应把后续普通 WM_CLOSE 放行。
    SendMessageW(hwnd, WM_ENDSESSION, FALSE, 0);
    send_close(hwnd);
    CHECK(close_requests == 1);
    CHECK(window.is_open());
    window.close();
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

// 槽位失效对齐（cocoa 7cd9c01 的 Windows 侧）：真实销毁恰回调一次；
// 拦截悬置期间不得回调；析构路径静默。
void check_closed_handler_lifecycle() {
    fns::kernel::win32_detail::Win32Window native;
    make_window(native, "closed_handler_native");
    int native_fired = 0;
    native.set_closed_handler([&native_fired] { ++native_fired; });
    send_close(native.hwnd());
    CHECK(native_fired == 1);
    CHECK(!native.is_open());

    // 已销毁后再走 close()/析构不得重复回调。
    native.close();
    CHECK(native_fired == 1);
}

void check_closed_handler_respects_suspend() {
    fns::kernel::win32_detail::Win32Window window;
    make_window(window, "closed_handler_suspend");
    const HWND hwnd = window.hwnd();

    int requests = 0;
    int closed = 0;
    window.set_close_request_handler([&requests] { ++requests; });
    window.set_closed_handler([&closed] { ++closed; });

    // 悬置：窗口存活，closed 不触发。
    send_close(hwnd);
    CHECK(requests == 1);
    CHECK(closed == 0);
    CHECK(window.is_open());

    // 程序化放行：真实销毁，closed 恰一次。
    window.close();
    CHECK(closed == 1);
    CHECK(!window.is_open());
}

void check_closed_handler_silent_in_destructor() {
    int closed = 0;
    {
        fns::kernel::win32_detail::Win32Window window;
        make_window(window, "closed_handler_dtor");
        window.set_closed_handler([&closed] { ++closed; });
        // 不调用 close()：析构内 DestroyWindow 走 WM_DESTROY 也不得回调。
    }
    CHECK(closed == 0);
}

}  // namespace

int main() {
    CHECK(fns::kernel::win32_detail::register_window_class());

    check_unarmed_closes_directly();
    check_armed_defers_and_close_confirms();
    check_query_end_session_and_final_close();
    check_end_session_cancel_does_not_force_close();
    check_disarm_restores_direct_close();
    check_closed_handler_lifecycle();
    check_closed_handler_respects_suspend();
    check_closed_handler_silent_in_destructor();

    std::printf("win32_close_guard_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
