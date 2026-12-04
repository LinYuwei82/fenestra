// 窗口生命周期（狗粮 #21）：win32 后端关闭副窗不杀主循环——仅最后一个存活
// 框架顶层窗销毁才退出；exit_on_last_window_closed=false 时窗销毁永不触发
// 退出，显式 quit() 仍有效。真实窗口＋真实消息循环，无交互桌面（会话 0）可跑。
//
// 判定时序说明（12-05 变异实测）：PostQuitMessage 之后经 PostThreadMessage
// 补投的 kTaskMessage 仍会先被泵出（WM_QUIT 滞留队列、队空才返回 0），
// 「销毁后嵌套 post 验证存活」对旧缺陷不红。正解＝泵启动前销毁（旧缺陷下
// WM_QUIT 已在队列，run() 立即返回），任务由独立线程延迟投递：旧缺陷下
// 返回发生在投递前→标志永不置位＝必红；修复后循环阻塞待消息＝必绿。
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>
#include <utility>

#include "fns/kernel/platform.h"
#include "fns/kernel/window.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) {                                                             \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            ++g_failures;                                                          \
        }                                                                          \
    } while (false)

constexpr auto kLatePostDelay = std::chrono::milliseconds(500);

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

// 场景 1：主＋副并存 → 泵启动前销毁副窗 → 循环仍须存活：晚到的跨线程任务
// 必须被处理（旧缺陷下 WM_QUIT 已排队，run() 立返，任务永不执行＝必红）。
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

    secondary->close();  // WM_DESTROY 同步派发；存活集合剩主窗

    std::thread late([raw_platform, main_raw, &loop_alive_after_secondary] {
        std::this_thread::sleep_for(kLatePostDelay);
        raw_platform->post([&loop_alive_after_secondary, main_raw] {
            loop_alive_after_secondary = true;  // 循环已死则永不执行
            main_raw->close();                  // 末窗销毁才退出
        });
    });

    const int exit_code = platform->run();
    late.join();
    CHECK(loop_alive_after_secondary);
    CHECK(exit_code == 0);
    CHECK(!main_raw->is_open());
    CHECK(!secondary->is_open());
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

    secondary->close();
    main_raw->close();  // 开关 false：销毁永不触发退出

    std::thread late([raw_platform, &alive_after_all_destroyed] {
        std::this_thread::sleep_for(kLatePostDelay);
        raw_platform->post([&alive_after_all_destroyed, raw_platform] {
            alive_after_all_destroyed = true;  // 旧缺陷／误消费开关下永不执行
            raw_platform->quit();              // 显式退出路径不受开关影响
        });
    });

    const int exit_code = platform->run();
    late.join();
    CHECK(alive_after_all_destroyed);
    CHECK(exit_code == 0);
}

// 场景 3（既有语义回归锚）：末窗销毁即退＝run() 在晚任务投递前返回。
void check_last_window_destroy_exits() {
    auto platform = fns::kernel::make_win32_platform();
    auto main_window = open_window(*platform, "fns21_solo");
    if (main_window == nullptr) {
        return;
    }
    bool late_task_ran = false;
    fns::kernel::Platform* raw_platform = platform.get();
    fns::kernel::Window* main_raw = main_window.get();

    main_raw->close();  // 唯一窗销毁＝末窗 → 平台判空后退

    std::thread late([raw_platform, &late_task_ran] {
        std::this_thread::sleep_for(kLatePostDelay);
        raw_platform->post([&late_task_ran] { late_task_ran = true; });
    });

    const int exit_code = platform->run();
    late.join();
    CHECK(exit_code == 0);
    CHECK(!main_raw->is_open());
    CHECK(!late_task_ran);  // 循环应已在投递前退出（与修复前旧语义一致）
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
