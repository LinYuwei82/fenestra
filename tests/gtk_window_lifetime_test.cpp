// GTK 槽位失效回归（对齐 cocoa 7cd9c01 / win32 closed handler）：
// "destroy" 信号恰回调一次；delete-event 悬置期间不回调；析构路径静默。
// 纯 GTK 对象机制，需 X 显示（无显示时 main 返回 77 由 CTest SKIP）。
#include "webkit_compat.h"

#include <cstdio>
#include <utility>

#include "fns/kernel/window.h"
#include "src/platform/linux/x11_webview.h"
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

// #27 布局回归：webview 挂进竖排 content() 盒后必须吃满客户区高度。
// 旧写法 gtk_container_add 在 GtkBox 上等价 pack_start(FALSE,FALSE)，
// 子窗塌成 1 像素高（wininfo 实测 1x1、页内 innerHeight=1）＝输入面死。
// 无 X 显示整测试 77 跳过；CI ubuntu 面 ctest 不在 Xvfb 下跑，此断言判据在真机档。
void check_webview_fills_content_box() {
    GtkWidget* raw = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    auto* window = new fns::kernel::X11Window(raw);
    gtk_window_set_default_size(GTK_WINDOW(raw), 640, 480);
    {
        // 作用域先行析构：GtkWebView 的 destroy 必须早于整窗销毁，否则对
        // 已销毁 widget 二次 gtk_widget_destroy 出 Gtk-CRITICAL。
        fns::kernel::detail::GtkWebView webview(window->content());
        gtk_widget_show_all(raw);
        if (!gtk_widget_get_realized(raw)) {
            gtk_widget_realize(raw);
        }
        GtkAllocation toplevel{};
        toplevel.x = 0;
        toplevel.y = 0;
        toplevel.width = 640;
        toplevel.height = 480;
        gtk_widget_size_allocate(raw, &toplevel);

        GList* children = gtk_container_get_children(GTK_CONTAINER(window->content()));
        CHECK(children != nullptr);
        if (children != nullptr) {
            GtkWidget* web = static_cast<GtkWidget*>(children->data);
            const int width = gtk_widget_get_allocated_width(web);
            const int height = gtk_widget_get_allocated_height(web);
            std::fprintf(stderr, "webview allocation: %dx%d\n", width, height);
            CHECK(width == 640);
            CHECK(height >= 400);  // 修复前实测塌成 1
            g_list_free(children);
        }
    }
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
    check_webview_fills_content_box();
    std::printf("gtk_window_lifetime_test: %s\n",
                g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
