#pragma once

#include <string>

#include "fns/kernel/log.h"
#include "mutation.h"
#include "round.h"

namespace fns::soak {

// 命令行面（从 main.cpp 拆出以守 500 行门槛）：解析＋合法性校验＋派生量计算。
struct Cli {
    Options options;
    Mutate mutate = Mutate::kNone;
    bool anchor_mode = false;
    bool help = false;
    fns::kernel::LogLevel log_level = fns::kernel::LogLevel::Warn;
    // 由 duration／interval 推导的采样点数。
    long long planned_rounds = 0;
};

// 返回 0 表示解析成功；非 0 直接作为进程退出码（用法错误＝64）。
// options.mutate 与 planes.webview_teardown_decidable 在此一并落定（口径单一真源）。
int parse_args(int argc, char** argv, Cli& cli);

}  // namespace fns::soak
