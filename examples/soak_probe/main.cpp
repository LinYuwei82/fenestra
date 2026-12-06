// soak 长跑探针（#12 长跑半边）：周期性跑 invoke／event／窗口建销／对话框守卫／
// 受控子进程五个平面，采样资源曲线，超阈值以非零码退出。
//
// 输出契约（scripts/soak_history.py 与本判定共用同一真源）：
//   stdout 只有 fns_soak* 机器可读行；内核日志留在 stderr（见 --log-level）。
//   fns_soak:         每轮一行曲线（kind=round／teardown；NA＝本平台无此取值面）
//   fns_soak_meta:    跑前口径（时长／平面／阈值／通道可用性）
//   fns_soak_probe:   观测面自检（Runtime 是否真起、UI 线程身份、槽位数）
//   fns_soak_dialog:  对话框真源判定表（逐分支计数）
//   fns_soak_summary: 结论行（pass／fail／undecidable／no_desktop ＋ 理由）
//   fns_soak_anchor:  变异锚结论（仅 --anchor 模式）
// 绝不拿 0 充数：读不出的通道写 NA，0 会把「无增长」判定变成假绿。
// 退出码：0 通过（锚模式＝锚抓住）／2 超阈值／3 不可判定／4 起不来／
//         5 变异锚未抓住／64 用法错误／77 宿主后端无桌面会话（跳过≠通过）
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <ctime>
#include <string>
#include <thread>
#include <vector>

#include "cli.h"
#include "fns/kernel/log.h"
#include "fixtures.h"
#include "mutation.h"
#include "round.h"
#include "sample.h"
#include "verdict.h"

namespace fns::soak {
#if defined(__APPLE__)
// 实现见 appkit_host.mm：把进程降为 accessory，长跑期间不抢前台焦点。
void configure_appkit_background();
#else
inline void configure_appkit_background() {}
#endif
}  // namespace fns::soak

namespace fns::soak {
namespace {

constexpr int kExitPass = 0;
constexpr int kExitThreshold = 2;
constexpr int kExitUndecidable = 3;
constexpr int kExitStartFailed = 4;
constexpr int kExitAnchorMissed = 5;
constexpr int kExitNoDesktop = 77;

const char* os_name() {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

const char* profile_name(bool host) { return host ? "host" : "null"; }

// 变异锚的期望理由：必须落在点名通道上，别处变红不算抓住（红因命中判据）。
bool anchor_caught(const Verdict& verdict, Mutate mutate) {
    switch (mutate) {
        case Mutate::kRss:
            return verdict.Has("rss_growth") || verdict.Has("rss_monotonic_run");
        case Mutate::kFd:
            return verdict.Has("fds_growth") || verdict.Has("fds_monotonic_run");
        case Mutate::kHandle:
#if defined(_WIN32)
            return verdict.Has("handles_growth") || verdict.Has("handles_monotonic_run");
#else
            // POSIX 无句柄表：同形状改挂线程通道（mutate_supported 已注明）。
            return verdict.Has("threads_growth") || verdict.Has("threads_monotonic_run");
#endif
        case Mutate::kSlot:
            return verdict.Has("live_window_growth") || verdict.Has("live_webview_growth");
        case Mutate::kZombie:
            return verdict.Has("zombie_residue");
        case Mutate::kNone:
            break;
    }
    return false;
}

std::string join(const std::vector<std::string>& items) {
    std::string out;
    for (const std::string& item : items) {
        if (!out.empty()) {
            out += ";";
        }
        out += item;
    }
    return out;
}

std::string channel_value(const Channel& channel) {
    if (!channel.readable) {
        return "NA";
    }
    return std::to_string(channel.value);
}

std::string utc_stamp() {
    const std::time_t now = std::time(nullptr);
    char stamp[32] = {0};
#if defined(_WIN32)
    std::tm tm{};
    if (gmtime_s(&tm, &now) == 0) {
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &tm);
    }
#else
    const std::tm* tm = gmtime(&now);
    if (tm != nullptr) {
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", tm);
    }
#endif
    return std::string(stamp);
}

void print_meta(const Options& options, const Channels& channels, long long planned_rounds,
                Mutate mutate, bool anchor_mode) {
    std::string available;
    std::string na;
    // 名称与 sample.cpp 的 expected_unavailable 词表一致，改名会让 NA 原因丢失。
    auto add = [&](const char* name, bool ok) {
        if (ok) {
            available += available.empty() ? name : std::string(",") + name;
            return;
        }
        const char* why = expected_unavailable(name);
        na += na.empty() ? name : std::string(",") + name;
        na += '=';
        na += why != nullptr ? why : "unreadable";
    };
    add("rss", channels.rss);
    add("fds", channels.fd);
    add("threads", channels.threads);
    add("handles", channels.handles);
    add("children", channels.children);
    add("zombies", channels.zombies);

    const Thresholds& th = options.thresholds;
    const std::string planes = std::string(bool_str(options.planes.invoke)) + "," +
                               bool_str(options.planes.event) + "," +
                               bool_str(options.planes.window) + "," +
                               bool_str(options.planes.dialog) + "," +
                               bool_str(options.planes.subprocess);
    std::printf("fns_soak_meta: label=%s os=%s profile=%s started=%s duration_s=%lld "
                "interval_s=%lld rounds=%lld mutate=%s anchor=%s channels=%s na=%s warmup=%d "
                "min_samples=%d rss_limit_kb=%lld fd_limit=%lld thread_limit=%lld "
                "handle_limit=%lld child_limit=%lld zombie_max=%lld live_window_limit=%lld "
                "live_webview_limit=%lld pending_limit=%lld subscriber_limit=%lld monotonic=%d "
                "churn_windows=%d churn_load=%s reload_main=%s notify=%s dialog_native=%s "
                "planes=%s\n",
                options.label.c_str(), os_name(), profile_name(options.host_platform),
                utc_stamp().c_str(), options.duration_s, options.interval_s, planned_rounds,
                mutate_name(mutate), bool_str(anchor_mode), available.c_str(), na.c_str(),
                th.warmup_samples, th.min_samples, th.rss_growth_kb, th.fd_growth,
                th.thread_growth, th.handle_growth, th.children_growth, th.zombie_max,
                th.live_window_growth, th.live_webview_growth, th.pending_max,
                th.subscriber_growth, th.monotonic_run, options.churn_windows,
                bool_str(options.churn_load), bool_str(options.reload_main),
                bool_str(options.notify), bool_str(options.dialog_native), planes.c_str());
    std::fflush(stdout);
}

void print_sample(const char* kind, const Record& record, const Options& options,
                  std::uint64_t frames) {
    const Sample& sample = record.sample;
    const RoundState& state = record.state;
    std::printf("fns_soak: kind=%s label=%s t_ms=%lld round=%d rss_kb=%s fds=%s threads=%s "
                "handles=%s children=%s zombies=%s live_windows=%d live_webviews=%d slots=%d "
                "pending=%lld subscribers=%lld invoke_ok=%lld events=%lld churned=%lld "
                "subproc=%lld dialog_bad=%lld frames=%llu ui_pumped=%s\n",
                kind, options.label.c_str(), sample.t_ms, sample.round,
                channel_value(sample.rss_kb).c_str(), channel_value(sample.fds).c_str(),
                channel_value(sample.threads).c_str(), channel_value(sample.handles).c_str(),
                channel_value(sample.children).c_str(), channel_value(sample.zombies).c_str(),
                state.live_windows, state.live_webviews, state.slots, state.pending,
                static_cast<long long>(state.subscribers), state.invoke_ok, state.events,
                state.churned, state.subproc,
                state.dialog_bad_accept, static_cast<unsigned long long>(frames),
                bool_str(state.ui_pumped));
    std::fflush(stdout);
}

struct LoopResult {
    std::vector<Record> records;
    long long rounds = 0;
};

// 节拍：每 interval 秒一条曲线。横轴是真实经过时间，本轮耗时计入其中，
// 因此只补差额；单轮偶发超时顺延下一采样点，不伪造等距样本。
LoopResult run_rounds(Workload& workload, const Options& options, long long planned_rounds) {
    LoopResult result;
    const auto start = std::chrono::steady_clock::now();
    for (long long round = 0; round < planned_rounds; ++round) {
        const long long t = elapsed_ms(start);
        Record record = workload.run_round(static_cast<int>(round), t);
        print_sample("round", record, options, workload.frames());
        result.records.push_back(record);
        result.rounds = round + 1;
        if (round + 1 >= planned_rounds) {
            break;
        }
        const long long period_ms = options.interval_s * 1000;
        const long long spent = elapsed_ms(start);
        const long long remainder = spent % period_ms;
        const long long wait = remainder == 0 ? period_ms : period_ms - remainder;
        if (wait > 0) {
            sleep_ms(wait);
        }
    }
    return result;
}

int real_main(int argc, char** argv) {
    Cli cli;
    const int usage_rc = parse_args(argc, argv, cli);
    if (usage_rc != 0) {
        return usage_rc;
    }
    if (cli.help) {
        return kExitPass;
    }
    Options& options = cli.options;

    const Channels channels = probe_channels();
    if (cli.anchor_mode) {
        std::string why;
        if (!mutate_supported(cli.mutate, why)) {
            // 本平台造不出该缺陷形态：锚记不可判定，绝不写「锚通过」。
            std::printf("fns_soak_anchor: mutate=%s caught=NA reason=%s\n",
                        mutate_name(cli.mutate), why.c_str());
            std::fflush(stdout);
            return kExitUndecidable;
        }
    } else if (options.mutate != Mutate::kNone) {
        std::string why;
        if (!mutate_supported(options.mutate, why)) {
            std::fprintf(stderr, "soak_probe: 本平台无法注入 %s：%s\n", mutate_name(options.mutate),
                         why.c_str());
            return kExitUndecidable;
        }
    }

    fns::kernel::set_log_level(cli.log_level);
    print_meta(options, channels, cli.planned_rounds, cli.mutate, cli.anchor_mode);

    Workload workload(options);
    std::string error;
    bool no_desktop = false;
    if (!workload.start(error, no_desktop)) {
        std::printf("fns_soak_summary: label=%s verdict=%s decidable=false reason=start_failed\n",
                    options.label.c_str(), no_desktop ? "no_desktop" : "start_failed");
        std::printf("fns_soak_detail: %s\n", error.c_str());
        std::fflush(stdout);
        return no_desktop ? kExitNoDesktop : kExitStartFailed;
    }
    if (options.host_platform) {
        // 宿主档：Runtime 已在主线程构造（ui_thread_id_＝主线程），降为后台不抢焦点。
        configure_appkit_background();
    }

    // 轮次本体跑在工作线程，触碰窗口的动作经 post 回 UI 线程；宿主档主线程进平台循环
    // 才能真正执行投递（null 后端 post 就地执行，同一段代码成立）。
    LoopResult loop;
    if (options.host_platform) {
        std::thread worker([&] {
            loop = run_rounds(workload, options, cli.planned_rounds);
            workload.request_quit();
        });
        const int loop_rc = workload.run_loop();
        worker.join();
        std::printf("fns_soak_meta: label=%s loop_exit=%d ui_pumped=%s\n", options.label.c_str(),
                    loop_rc, bool_str(workload.ui_pumped()));
    } else {
        loop = run_rounds(workload, options, cli.planned_rounds);
    }

    const RuntimeProbe probe = workload.probe();
    std::printf("fns_soak_probe: runtime_up=%s ui_thread_identity=%s windows=%zu\n",
                bool_str(probe.runtime_up), bool_str(probe.ui_thread_identity), probe.windows);
    std::printf("fns_soak_dialog: label=%s %s\n", options.label.c_str(),
                workload.dialog_table().c_str());
    std::fflush(stdout);

    const std::uint64_t pending = workload.finish();
    std::printf("fns_soak_counters: label=%s pending=%llu frames=%llu %s\n", options.label.c_str(),
                static_cast<unsigned long long>(pending),
                static_cast<unsigned long long>(workload.frames()),
                workload.dialog_table().c_str());
    // 拆除后的补样：Runtime 已析构，资源读数应回落。kind=teardown 不进曲线判定。
    Record tail;
    tail.sample = take_sample(loop.records.empty() ? 0 : loop.records.back().sample.t_ms, -1);
    tail.state = loop.records.empty() ? RoundState{} : loop.records.back().state;
    print_sample("teardown", tail, options, workload.frames());
    std::fflush(stdout);

    const Verdict verdict = judge(loop.records, channels, options.thresholds, options.planes);
    const char* verdict_name =
        !verdict.decidable ? "undecidable" : (verdict.pass ? "pass" : "fail");
    std::printf("fns_soak_summary: label=%s verdict=%s decidable=%s rounds=%lld reasons=%s "
                "notes=%s\n",
                options.label.c_str(), verdict_name, bool_str(verdict.decidable), loop.rounds,
                join(verdict.reasons).c_str(), join(verdict.notes).c_str());
    std::fflush(stdout);

    if (cli.anchor_mode) {
        const bool caught = anchor_caught(verdict, cli.mutate);
        std::printf("fns_soak_anchor: mutate=%s caught=%s expected=red verdict=%s\n",
                    mutate_name(cli.mutate), bool_str(caught), verdict_name);
        std::fflush(stdout);
        return caught ? kExitPass : kExitAnchorMissed;
    }
    if (!verdict.decidable) {
        return kExitUndecidable;
    }
    return verdict.pass ? kExitPass : kExitThreshold;
}

}  // namespace
}  // namespace fns::soak

int main(int argc, char** argv) { return fns::soak::real_main(argc, argv); }
