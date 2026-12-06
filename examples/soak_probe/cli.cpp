// soak 探针命令行解析（真源＝cli.h 的 Cli 结构）。
#include "cli.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "fns/kernel/log.h"
#include "mutation.h"
#include "round.h"
#include "verdict.h"

namespace fns::soak {
namespace {

constexpr int kExitUsage = 64;

void usage() {
    std::printf(
        "用法: soak_probe [选项]\n"
        "  --duration S        总时长秒（默认 7200＝2h；判据要求 >=2h）\n"
        "  --interval S        采样间隔秒（默认 30）\n"
        "  --platform host|null 后端档位（默认 host；null 无显示依赖）\n"
        "  --planes CSV        all 或 invoke,event,window,dialog,subprocess 子集\n"
        "  --mutate NAME       注入单调增长缺陷（none|rss|fd|handle|slot|zombie）\n"
        "  --anchor NAME       变异锚：注入 NAME 并要求判定必红，未抓住退出 5\n"
        "  --label TEXT        本轮标签（进归档）\n"
        "  --churn-windows N   每轮建销窗口数（默认 1；0＝关窗面不跑）\n"
        "  --no-churn-load     churn 窗口不导航（不拉起渲染进程）\n"
        "  --reload-main       每轮重启主窗 WebView（自动放开重启上限）\n"
        "  --notify            每轮发一条系统通知（默认关）\n"
        "  --dialog-native     真弹模态面板（阻塞 UI 线程，需人工值守）\n"
        "  --settle-ms N       每轮末等待槽位回收（默认 150）\n"
        "  --ui-wait-ms N      单次回投有界等待（默认 8000）\n"
        "  --warmup N          暖机样本数（默认 6）\n"
        "  --min-samples N     判定最少样本（默认 12）\n"
        "  --rss-limit-kb N --fd-limit N --thread-limit N --handle-limit N\n"
        "  --monotonic N       单调增长段长度门限（默认 8）\n"
        "  --log-level L       trace|debug|info|warn|error（默认 warn；日志走 stderr）\n"
        "  --help\n");
}

bool parse_planes(const std::string& text, PlaneFlags& flags) {
    PlaneFlags parsed;
    parsed.invoke = parsed.event = parsed.window = parsed.dialog = parsed.subprocess = false;
    if (text == "all") {
        flags = PlaneFlags{};
        return true;
    }
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t comma = text.find(',', pos);
        const std::string item =
            text.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        if (item.empty()) {
            // 容忍尾随逗号
        } else if (item == "invoke") {
            parsed.invoke = true;
        } else if (item == "event") {
            parsed.event = true;
        } else if (item == "window") {
            parsed.window = true;
        } else if (item == "dialog") {
            parsed.dialog = true;
        } else if (item == "subprocess") {
            parsed.subprocess = true;
        } else {
            return false;
        }
        if (comma == std::string::npos) {
            break;
        }
        pos = comma + 1;
    }
    flags = parsed;
    return true;
}

bool need_value(int argc, char** argv, int& index, const char* flag, const char*& out) {
    if (index + 1 < argc) {
        out = argv[++index];
        return true;
    }
    std::fprintf(stderr, "soak_probe: %s 缺少取值\n", flag);
    return false;
}

bool parse_ll(const char* text, long long& out) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    char* end = nullptr;
    const long long value = std::strtoll(text, &end, 10);
    if (end == nullptr || *end != '\0') {
        return false;
    }
    out = value;
    return true;
}

bool apply_number(Cli& cli, const std::string& flag, long long parsed) {
    Options& options = cli.options;
    Thresholds& th = options.thresholds;
    if (flag == "--duration") {
        options.duration_s = parsed;
    } else if (flag == "--interval") {
        options.interval_s = parsed;
    } else if (flag == "--churn-windows") {
        options.churn_windows = static_cast<int>(parsed);
    } else if (flag == "--settle-ms") {
        options.settle_ms = static_cast<int>(parsed);
    } else if (flag == "--ui-wait-ms") {
        options.ui_wait_ms = static_cast<int>(parsed);
    } else if (flag == "--warmup") {
        th.warmup_samples = static_cast<int>(parsed);
    } else if (flag == "--min-samples") {
        th.min_samples = static_cast<int>(parsed);
    } else if (flag == "--rss-limit-kb") {
        th.rss_growth_kb = parsed;
    } else if (flag == "--fd-limit") {
        th.fd_growth = parsed;
    } else if (flag == "--thread-limit") {
        th.thread_growth = parsed;
    } else if (flag == "--handle-limit") {
        th.handle_growth = parsed;
    } else if (flag == "--monotonic") {
        th.monotonic_run = static_cast<int>(parsed);
    } else {
        return false;
    }
    return true;
}

bool is_number_flag(const std::string& flag) {
    static const char* kNames[] = {"--duration",
                                   "--interval",
                                   "--churn-windows",
                                   "--settle-ms",
                                   "--ui-wait-ms",
                                   "--warmup",
                                   "--min-samples",
                                   "--rss-limit-kb",
                                   "--fd-limit",
                                   "--thread-limit",
                                   "--handle-limit",
                                   "--monotonic"};
    for (const char* name : kNames) {
        if (flag == name) {
            return true;
        }
    }
    return false;
}

}  // namespace

int parse_args(int argc, char** argv, Cli& cli) {
    Options& options = cli.options;
    bool have_mutate = false;

    for (int i = 1; i < argc; ++i) {
        const std::string flag = argv[i];
        const char* value = nullptr;
        if (flag == "--help" || flag == "-h") {
            usage();
            cli.help = true;
            return 0;
        } else if (flag == "--platform") {
            if (!need_value(argc, argv, i, "--platform", value)) {
                return kExitUsage;
            }
            if (std::strcmp(value, "host") == 0) {
                options.host_platform = true;
            } else if (std::strcmp(value, "null") == 0) {
                options.host_platform = false;
            } else {
                std::fprintf(stderr, "soak_probe: --platform 只接受 host|null\n");
                return kExitUsage;
            }
        } else if (flag == "--planes") {
            if (!need_value(argc, argv, i, "--planes", value) ||
                !parse_planes(value, options.planes)) {
                std::fprintf(stderr, "soak_probe: --planes 取值非法\n");
                return kExitUsage;
            }
        } else if (flag == "--mutate" || flag == "--anchor") {
            if (!need_value(argc, argv, i, flag.c_str(), value) ||
                !parse_mutate(value, cli.mutate)) {
                std::fprintf(stderr, "soak_probe: %s 取值非法\n", flag.c_str());
                return kExitUsage;
            }
            cli.anchor_mode = flag == "--anchor";
            have_mutate = true;
        } else if (flag == "--label") {
            if (!need_value(argc, argv, i, "--label", value)) {
                return kExitUsage;
            }
            options.label = value;
        } else if (flag == "--no-churn-load") {
            options.churn_load = false;
        } else if (flag == "--reload-main") {
            options.reload_main = true;
        } else if (flag == "--notify") {
            options.notify = true;
        } else if (flag == "--dialog-native") {
            options.dialog_native = true;
        } else if (is_number_flag(flag)) {
            if (!need_value(argc, argv, i, flag.c_str(), value)) {
                return kExitUsage;
            }
            long long parsed = 0;
            if (!parse_ll(value, parsed) || parsed < 0 || !apply_number(cli, flag, parsed)) {
                std::fprintf(stderr, "soak_probe: %s 需要非负整数\n", flag.c_str());
                return kExitUsage;
            }
        } else if (flag == "--log-level") {
            if (!need_value(argc, argv, i, "--log-level", value) ||
                !fns::kernel::parse_log_level(value, cli.log_level)) {
                std::fprintf(stderr, "soak_probe: --log-level 取值非法\n");
                return kExitUsage;
            }
        } else {
            std::fprintf(stderr, "soak_probe: 未知选项 %s（--help）\n", flag.c_str());
            return kExitUsage;
        }
    }

    if (options.duration_s <= 0 || options.interval_s <= 0) {
        std::fprintf(stderr, "soak_probe: duration／interval 必须为正\n");
        return kExitUsage;
    }
    if (cli.anchor_mode && cli.mutate == Mutate::kNone) {
        std::fprintf(stderr, "soak_probe: --anchor 需要指定缺陷形态（rss|fd|handle|slot|zombie）\n");
        return kExitUsage;
    }
    (void)have_mutate;
    options.mutate = cli.mutate;

    long long rounds = options.duration_s / options.interval_s;
    if (options.duration_s % options.interval_s != 0) {
        ++rounds;
    }
    cli.planned_rounds = rounds < 1 ? 1 : rounds;

    // 对象图通道能否判定取决于后端：null 后端关窗不触发平台 closed 回调，
    // live_webviews 单调增长属后端语义，不得据此判红或判绿。
    options.planes.webview_teardown_decidable = options.host_platform;
    return 0;
}

}  // namespace fns::soak
