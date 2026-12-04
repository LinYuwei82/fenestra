// 窗口生命周期（狗粮 #21）：win32 后端关闭副窗不杀主循环——仅最后一个存活
// 框架顶层窗销毁才退出；exit_on_last_window_closed=false 时窗销毁永不触发
// 退出，显式 quit() 仍有效。真实窗口＋真实消息循环，无交互桌面（会话 0）可跑。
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

fns::kernel::WindowOptions make_options(const char* title) {
    fns::kernel::WindowOptions options;
    options.title = title;
    options.width = 320;
    options.height = 200;
    return options;
}

std::unique_ptr<fns::kernel::Window> open_window(fns::kernel::Platform& platform,
                                                 const char* title) {
    auto result = platform.create_window(make_options(title));
    if (!result.has_value()) {
        std::fprintf(stderr, "FAIL create_window(%s)\n", title);
        ++g_failures;
        return nullptr;
    }
    auto window = std::move(*result);
    window->show();
    return window;
}

// 场景 1：主＋副并存 → 销毁副窗 → 循环存活（后续 post 可执行）；
// 再销毁末窗（主）→ run 返回。旧缺陷（WM_DESTROY 无条件 PostQuitMessage）
// 下第二拍任务不会执行，本用例必红。
void check_secondary_destroy_keeps_loop() {
    auto platform = fns::kernel::make_win32_platform();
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
            loop_alive_after_secondary = true;  // 循环被副窗销毁杀掉则永不执行
            main_raw->close();                  // 末窗销毁才退出
        });
    });

    const int exit_code = platform->run();
    CHECK(loop_alive_after_secondary);
    CHECK(exit_code == 0);
    CHECK(!main_raw->is_open());
    CHECK(!secondary_raw->is_open());
}

// 场景 2：开关置 false（托盘常驻语义）→ 销毁全部窗循环仍存活，显式 quit() 收口。
void check_exit_disabled_never_quits_on_destroy() {
    auto platform = fns::kernel::make_win32_platform();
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
            alive_after_all_destroyed = true;  // 旧缺陷／默认开关下永不执行
            raw_platform->quit();              // 显式退出路径不受开关影响
        });
    });

    const int exit_code = platform->run();
    CHECK(alive_after_all_destroyed);
    CHECK(exit_code == 0);
}

// 场景 3（既有语义回归锚）：单主窗销毁即末窗 → run 返回。
void check_last_window_destroy_exits() {
    auto platform = fns::kernel::make_win32_platform();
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
    check_secondary_destroy_keeps_loop();
    check_exit_disabled_never_quits_on_destroy();
    check_last_window_destroy_exits();
    if (g_failures != 0) {
        std::fprintf(stderr, "win32_window_lifetime: %d failures\n", g_failures);
        return 1;
    }
    std::fprintf(stderr, "win32_window_lifetime: ok\n");
    return 0;
}
