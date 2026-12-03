// GTK 槽位失效回归（对齐 cocoa 7cd9c01 / win32 closed handler）：
// "destroy" 信号恰回调一次；delete-event 悬置期间不回调；析构路径静默。
// 纯 GTK 对象机制，需 X 显示（无显示时 main 返回 77 由 CTest SKIP）。
#include "webkit_compat.h"

#include <cstdio>
#include <utility>

#include "fns/kernel/window.h"
#include "src/platform/linux/x11_window.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

fns::kernel::X11Window* make_window(GtkWidget* raw) {
    auto* window = new fns::kernel::X11Window(raw);
    gtk_widget_show_all(raw);
    return window;
}

void check_destroy_fires_closed_once() {
    GtkWidget* raw = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    auto* window = make_window(raw);
    int closed = 0;
    window->set_closed_handler([&closed] { ++closed; });

    // 程序化关闭：gtk_widget_destroy 触发 "destroy"，恰一次。
    window->close();
    CHECK(closed == 1);
    CHECK(!window->is_open());
    delete window;
}

void check_suspend_blocks_closed() {
    GtkWidget* raw = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    auto* window = make_window(raw);
    int requests = 0;
    int closed = 0;
    window->set_close_request_handler([&requests] { ++requests; });
    window->set_closed_handler([&closed] { ++closed; });

    // 模拟 WM 删除请求：悬置返回 TRUE，窗口存活，closed 不触发。
    GdkEvent* event = gdk_event_new(GDK_DELETE);
    gboolean pending = FALSE;
    g_signal_emit_by_name(raw, "delete-event", event, &pending);
    gdk_event_free(event);
    CHECK(pending == TRUE);
    CHECK(requests == 1);
    CHECK(closed == 0);

    // 程序化放行：真实销毁，closed 恰一次。
    window->close();
    CHECK(closed == 1);
    CHECK(!window->is_open());
    delete window;
}

void check_destructor_silent() {
    GtkWidget* raw = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    auto* window = make_window(raw);
    int closed = 0;
    window->set_closed_handler([&closed] { ++closed; });
    // 不 close：析构内 gtk_widget_destroy 走 "destroy" 也不得回调。
    delete window;
    CHECK(closed == 0);
}

}  // namespace

int main() {
    if (gtk_init_check(nullptr, nullptr) == FALSE) {
        std::fprintf(stderr, "no X display; skipping\n");
        return 77;
    }
    check_destroy_fires_closed_once();
    check_suspend_blocks_closed();
    check_destructor_silent();
    std::printf("gtk_window_lifetime_test: %s\n",
                g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
