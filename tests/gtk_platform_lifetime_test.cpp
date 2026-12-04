// 窗口生命周期（狗粮 #21，x11gtk 半）：关闭副窗不杀主循环——destroy 信号只在
// windows_ 空集且开关开启时请求退出；exit_on_last_window_closed=false 时窗销毁
// 永不触发退出，显式 quit() 仍有效。需 X 显示（无显示时 main 返回 77 由 CTest SKIP）。
#include "webkit_compat.h"

#include <cstdio>
#include <memory>
#include <utility>

#include "fns/kernel/platform.h"
#include "fns/kernel/window.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

std::unique_ptr<fns::kernel::Window> open_window(fns::kernel::Platform& platform,
                                                 const char* title) {
    fns::kernel::WindowOptions options;
    options.title = title;
    options.width = 320;
    options.height = 200;
    auto result = platform.create_window(options);
    if (!result.has_value()) {
        std::fprintf(stderr, "FAIL create_window(%s)\n", title);
        ++g_failures;
        return nullptr;
    }
    auto window = std::move(*result);
    window->show();
    return window;
}

// 场景 1：主＋副并存 → 销毁副窗 → 循环存活；销毁末窗 → run 返回。
// 旧行为（destroy 无条件 gtk_main_quit）下第二拍 idle 不执行，本用例必红。
void check_secondary_destroy_keeps_loop() {
    auto platform = fns::kernel::make_x11_platform();
    auto main_window = open_window(*platform, "fns21_main");
    auto secondary = open_window(*platform, "fns21_secondary");
    if (main_window == nullptr || secondary == nullptr) {
        return;
    }
    bool loop_alive_after_secondary = false;
    fns::kernel::Platform* raw_platform = platform.get();
    fns::kernel::Window* main_raw = main_window.get();
    fns::kernel::Window* secondary_raw = secondary.get();

    raw_platform->post([&, raw_platform, main_raw, secondary_raw] {
        secondary_raw->close();
        raw_platform->post([&loop_alive_after_secondary, raw_platform, main_raw] {
            loop_alive_after_secondary = true;
            main_raw->close();
        });
    });

    const int exit_code = platform->run();
    CHECK(loop_alive_after_secondary);
    CHECK(exit_code == 0);
    CHECK(!main_raw->is_open());
    CHECK(!secondary_raw->is_open());
}

// 场景 2：开关置 false → 销毁全部窗循环仍存活，显式 quit() 收口。
void check_exit_disabled_never_quits_on_destroy() {
    auto platform = fns::kernel::make_x11_platform();
    platform->set_exit_on_last_window_closed(false);
    auto main_window = open_window(*platform, "fns21_off_main");
    auto secondary = open_window(*platform, "fns21_off_secondary");
    if (main_window == nullptr || secondary == nullptr) {
        return;
    }
    bool alive_after_all_destroyed = false;
    fns::kernel::Platform* raw_platform = platform.get();
    fns::kernel::Window* main_raw = main_window.get();
    fns::kernel::Window* secondary_raw = secondary.get();

    raw_platform->post([&, raw_platform, main_raw, secondary_raw] {
        secondary_raw->close();
        main_raw->close();
        raw_platform->post([&alive_after_all_destroyed, raw_platform] {
            alive_after_all_destroyed = true;
            raw_platform->quit();
        });
    });

    const int exit_code = platform->run();
    CHECK(alive_after_all_destroyed);
    CHECK(exit_code == 0);
}

// 场景 3（回归锚）：单主窗销毁即末窗 → run 返回。
void check_last_window_destroy_exits() {
    auto platform = fns::kernel::make_x11_platform();
    auto main_window = open_window(*platform, "fns21_solo");
    if (main_window == nullptr) {
        return;
    }
    fns::kernel::Window* main_raw = main_window.get();
    platform->post([main_raw] { main_raw->close(); });
    const int exit_code = platform->run();
    CHECK(exit_code == 0);
    CHECK(!main_raw->is_open());
}

}  // namespace

int main() {
    if (gtk_init_check(nullptr, nullptr) == FALSE) {
        std::fprintf(stderr, "no X display; skipping\n");
        return 77;
    }
    check_secondary_destroy_keeps_loop();
    check_exit_disabled_never_quits_on_destroy();
    check_last_window_destroy_exits();
    std::printf("gtk_platform_lifetime_test: %s\n",
                g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
