// 内置命令注册统一编排（#9 WP1 顺手拆）：runtime.cpp 触及 500 行门槛后，
// register_*_commands 家族调用集中至此，顺序即依赖序（全部先于窗口创建，
// 页面首帧即可调用）。各命令面实现仍在同名 runtime_*.cpp。
#include "fns/kernel/runtime.h"

namespace fns::kernel {

void Runtime::register_builtin_commands() {
    // 内置关窗命令（狗粮 #19）：前端收到 window.close_requested 确认后经此
    // 放行关闭。
    register_window_commands();
    // 内置关于页命令：about.info 取数据，about.open 打开默认/自定义页面。
    register_about_commands();
    // 内置热键命令（#8 WP1）：hotkey.register / unregister / list，
    // 命中经 hotkey.pressed 主题回传（payload {"id","combo"}）。
    register_hotkey_commands();
    // 内置自启命令（#8 WP2）：app.autostart_set / app.autostart_get，
    // 查询一律回读系统真状态（内存缓存在企业策略/手动删除场景会说谎）。
    register_autostart_commands();
    // 内置窗口状态命令（WP3 window.get_state/apply_state＋WP4 无边框四命令）；
    // 装配期恢复与退出快照见 load_window_state_snapshot / restore_window_state。
    register_window_state_commands();
    register_frameless_commands();
    // 内置 shell 命令（#9 WP1）：仅当 Fenestra.toml [shell] 有声明。
    register_shell_commands();
    // 内置 http 命令（#9 WP2）：仅当 Fenestra.toml [http] 有声明。
    register_http_commands();
}

}  // namespace fns::kernel
