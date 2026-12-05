// #8 追赶项 A 真机验收驱动程序：argv 分模式，判据全部落 stdout（SHOWCASE 前缀）
// 与框架 stderr JSONL，供三平台 ssh/脚本回收归档（docs/catchup-window-system.md §4）。
// 不是自动测试（不注册 ctest）：真机档由剧本注入键鼠/探针对拍后落 evidence。
// 本文件只做分发；公共件在 common.h，模式在 modes_system / modes_window /
// modes_forward（结构性分文件保持 500 行闸门内）。
//
// 用法：
//   system_showcase hotkey       --combo "Ctrl+Alt+F12" [--hold 15000]
//   system_showcase autostart    --action on|off|get [--app-id X] [--args "..."]
//   system_showcase state        --file PATH [--offscreen] [--corrupt]
//                                [--move x y] [--maximize] [--hold 800]
//   system_showcase frameless    [--opaque] [--drag-probe] [--hold 20000]
//   system_showcase focus        [--rounds 3]
//   system_showcase instance     [--id TOKEN] [--arg A ...] [--hold 15000]
//   system_showcase instance-page [--id TOKEN] [--arg A ...] [--focus 0|1]
//                                [--hold 15000]
//   （instance-page＝页面级「转发只达目标窗」双窗订阅档：Primary 起双窗采集页，
//    剧本另起 `instance --id 同 --arg ...` 触发 Secondary 转发）
#include "common.h"

int main(int argc, char** argv) {
    const fns::showcase::Argv v(argv, argv + argc);
    if (v.size() < 2) {
        std::fprintf(stderr,
                     "usage: system_showcase "
                     "<hotkey|autostart|state|frameless|focus|instance|instance-page> [opts]\n");
        return 64;
    }
    const std::string mode = v[1];
    namespace sc = fns::showcase;
    if (mode == "hotkey") {
        return sc::mode_hotkey(v);
    }
    if (mode == "autostart") {
        return sc::mode_autostart(v);
    }
    if (mode == "state") {
        return sc::mode_state(v);
    }
    if (mode == "frameless") {
        return sc::mode_frameless(v);
    }
    if (mode == "focus") {
        return sc::mode_focus(v);
    }
    if (mode == "instance") {
        return sc::mode_instance(v);
    }
    if (mode == "instance-page") {
        return sc::mode_instance_page(v);
    }
    std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
    return 64;
}
