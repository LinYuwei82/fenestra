#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "sample.h"

namespace fns::soak {

// 阈值判定（#12 长跑半边的门）：口径复用 scripts/bench_history.py 的「历史中位数
// ＋相对容差」思路在单档内的体现——基线取暖机后前段样本的中位数，比较量取尾段
// 中位数/峰值的增量，避免用「最后一个点」这种单样本毛刺定生死。
// 数值门限直接对齐 examples/leak_probe（同机同 profile 已验证过的量级），不另发明一套。

// 本条曲线属于哪个判定通道。
enum class Chan {
    kRss,
    kFd,
    kThreads,
    kHandles,
    kChildren,
    kZombies,
    kLiveWindows,
    kLiveWebviews,
    kPending,
    kSubscribers,
};

// 判定所需的工作负载面（哪个面没跑证据，判定就必须是「不可判定」而非绿）。
struct PlaneFlags {
    bool invoke = true;
    bool event = true;
    bool window = true;
    bool dialog = true;
    bool subprocess = true;
    // 对象图通道能否判定：null 后端关窗不触发平台 closed 回调，槽位永不拆除，
    // live_webviews 单调增长属后端语义而非产品泄漏，该平台必须记「不可判定」。
    bool webview_teardown_decidable = true;
};

struct Thresholds {
    // 暖机样本数：前 N 个样本不参与增长判定（首次 JIT/字体缓存/WebView 预热）。
    int warmup_samples = 6;
    // 样本数下限：不足则只报「样本不足」，不给绿。
    int min_samples = 12;
    // 曲线增量门限（对齐 leak_probe 的 24 MiB / 32 句柄）。
    long long rss_growth_kb = 24 * 1024;
    long long fd_growth = 8;
    long long thread_growth = 8;
    long long handle_growth = 32;
    // 子进程与僵尸：期望零残留。
    long long children_growth = 0;
    long long zombie_max = 0;
    // 对象图：长跑末态相对稳态不得净增。
    long long live_window_growth = 0;
    long long live_webview_growth = 0;
    // 执行器在途请求与订阅净增：长跑末态必须归零。
    long long pending_max = 0;
    long long subscriber_growth = 0;
    // 单调增长段长度：连续 N 个样本「逐点上升（超过每步容差）」即判为单调增长。
    // 持平段会断掉计数——平台期正是判据要的形状，不能算成单调。
    int monotonic_run = 8;
    // 每步容差，仅用于 RSS（KiB 量级）通道；计数型通道按 0 处理。
    long long monotonic_eps_kb = 64;
};

struct Verdict {
    // pass 仅在「可判定且无任何理由」时为真；不可判定绝不写绿。
    bool pass = false;
    bool decidable = true;
    std::vector<std::string> reasons;
    std::vector<std::string> notes;

    bool Has(std::string_view needle) const;
};

// 对整段采样做判定。records 为按时间升序的样本（含每轮工作负载证据）。
struct Record {
    Sample sample;
    RoundState state;
};

Verdict judge(const std::vector<Record>& records, const Channels& channels,
              const Thresholds& thresholds, const PlaneFlags& planes);

// 通道名（用于 fns_soak 行的字段名与理由文案，保持单一真源）。
const char* chan_name(Chan chan);

}  // namespace fns::soak
