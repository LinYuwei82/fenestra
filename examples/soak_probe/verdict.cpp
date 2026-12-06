#include "verdict.h"

#include <algorithm>
#include <cstddef>

#include "sample.h"

namespace fns::soak {
namespace {

// 单通道样本序列（只含暖机之后的点）。
struct Series {
    std::vector<long long> values;
    int readable_count = 0;
    int total = 0;

    bool empty() const { return values.empty(); }
    // 读数断断续续（可读样本不足一半）时，任何增长结论都站不住：必须转不可判定。
    bool sparse() const { return readable_count * 2 < total; }

    long long median(std::size_t begin, std::size_t end) const {
        if (begin >= end) {
            return 0;
        }
        std::vector<long long> part(values.begin() + static_cast<std::ptrdiff_t>(begin),
                                    values.begin() + static_cast<std::ptrdiff_t>(end));
        std::sort(part.begin(), part.end());
        const std::size_t mid = part.size() / 2;
        if (part.size() % 2 == 1) {
            return part[mid];
        }
        return (part[mid - 1] + part[mid]) / 2;
    }

    // 基线＝前 1/3 中位数（对齐 bench_history 的中位数口径，抗单点毛刺）。
    long long head_median() const {
        const std::size_t n = values.size();
        const std::size_t take = std::max<std::size_t>(1, n / 3);
        return median(0, take);
    }
    long long tail_median() const {
        const std::size_t n = values.size();
        const std::size_t take = std::max<std::size_t>(1, n / 3);
        return median(n - take, n);
    }
    long long peak() const {
        long long best = 0;
        for (const long long value : values) {
            best = std::max(best, value);
        }
        return best;
    }
    long long last() const { return values.empty() ? 0 : values.back(); }

    // 最长「连续上升」段：持平＝平台期（正是判据要的形状），必须断段，
    // 否则一条完全平稳的曲线会被判成单调增长（实测判例：fds 恒 45 被记
    // monotonic_run=14）。eps 只对 KiB 量级的 RSS 通道有意义，计数型通道传 0。
    int longest_monotonic_run(long long eps) const {
        int best = values.empty() ? 0 : 1;
        int run = best;
        for (std::size_t i = 1; i < values.size(); ++i) {
            if (values[i] > values[i - 1] + eps) {
                ++run;
            } else {
                run = 1;
            }
            best = std::max(best, run);
        }
        return best;
    }
};

const Channel* sample_channel(const Sample& sample, Chan chan) {
    switch (chan) {
        case Chan::kRss:
            return &sample.rss_kb;
        case Chan::kFd:
            return &sample.fds;
        case Chan::kThreads:
            return &sample.threads;
        case Chan::kHandles:
            return &sample.handles;
        case Chan::kChildren:
            return &sample.children;
        case Chan::kZombies:
            return &sample.zombies;
        // 以下四路来自每轮的工作负载证据（RoundState），不在采样器里：
        case Chan::kLiveWindows:
        case Chan::kLiveWebviews:
        case Chan::kPending:
        case Chan::kSubscribers:
            return nullptr;
    }
    return nullptr;
}

long long state_channel(const RoundState& state, Chan chan) {
    switch (chan) {
        case Chan::kLiveWindows:
            return state.live_windows;
        case Chan::kLiveWebviews:
            return state.live_webviews;
        case Chan::kPending:
            return state.pending;
        case Chan::kSubscribers:
            return state.subscribers;
        default:
            return 0;
    }
}

// 曲线通道（来自 take_sample）：可用性由采样器自报。
Series collect(const std::vector<Record>& post, Chan chan) {
    Series series;
    series.total = static_cast<int>(post.size());
    for (const Record& record : post) {
        const Channel* channel = sample_channel(record.sample, chan);
        if (channel == nullptr) {
            continue;
        }
        if (channel->readable) {
            series.readable_count++;
            series.values.push_back(channel->value);
        }
    }
    return series;
}

// 工作负载面通道（来自每轮 RoundState）：恒可取，无 NA 语义。
Series collect_state(const std::vector<Record>& post, Chan chan) {
    Series series;
    series.total = static_cast<int>(post.size());
    series.readable_count = series.total;
    for (const Record& record : post) {
        series.values.push_back(state_channel(record.state, chan));
    }
    return series;
}

// 曲线判定：增量门限（尾中位数 − 头中位数，峰值同检）＋单调增长段。
void judge_curve(Verdict& verdict, const Series& series, Chan chan, long long growth_limit,
                 int monotonic_run, long long eps) {
    const std::string name = chan_name(chan);
    if (series.sparse()) {
        verdict.decidable = false;
        verdict.reasons.push_back("channel_sparse:" + name);
        return;
    }
    const long long growth = std::max(series.tail_median(), series.peak()) - series.head_median();
    if (growth > growth_limit) {
        verdict.reasons.push_back(name + "_growth=" + std::to_string(growth) + ">" +
                                  std::to_string(growth_limit));
    }
    if (series.longest_monotonic_run(eps) >= monotonic_run) {
        verdict.reasons.push_back(name + "_monotonic_run=" +
                                  std::to_string(series.longest_monotonic_run(eps)));
    }
}

const char* channel_api_name(Chan chan) {
    switch (chan) {
        case Chan::kRss:
            return "rss";
        case Chan::kFd:
            return "fds";
        case Chan::kThreads:
            return "threads";
        case Chan::kHandles:
            return "handles";
        case Chan::kChildren:
            return "children";
        case Chan::kZombies:
            return "zombies";
        default:
            return nullptr;
    }
}

// 判定一条曲线在本平台是否「本就没有取值面」：返回 true 表示记 NA、不参与判定。
bool note_expected_na(Verdict& verdict, Chan chan) {
    const char* api = channel_api_name(chan);
    if (api == nullptr) {
        return false;
    }
    const char* reason = expected_unavailable(api);
    if (reason == nullptr) {
        return false;
    }
    verdict.notes.push_back(std::string("channel_na_expected:") + api + "=" + reason);
    return true;
}

bool any_readable(const std::vector<Record>& post, Chan chan) {
    for (const Record& record : post) {
        const Channel* channel = sample_channel(record.sample, chan);
        if (channel != nullptr && channel->readable) {
            return true;
        }
    }
    return false;
}

}  // namespace

const char* chan_name(Chan chan) {
    switch (chan) {
        case Chan::kRss:
            return "rss";
        case Chan::kFd:
            return "fds";
        case Chan::kThreads:
            return "threads";
        case Chan::kHandles:
            return "handles";
        case Chan::kChildren:
            return "children";
        case Chan::kZombies:
            return "zombies";
        case Chan::kLiveWindows:
            return "live_windows";
        case Chan::kLiveWebviews:
            return "live_webviews";
        case Chan::kPending:
            return "pending";
        case Chan::kSubscribers:
            return "subscribers";
    }
    return "unknown";
}

bool Verdict::Has(std::string_view needle) const {
    for (const std::string& reason : reasons) {
        if (reason.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

Verdict judge(const std::vector<Record>& records, const Channels& channels,
              const Thresholds& thresholds, const PlaneFlags& planes) {
    Verdict verdict;

    if (static_cast<int>(records.size()) <= thresholds.warmup_samples) {
        verdict.decidable = false;
        verdict.reasons.push_back("insufficient_samples=" + std::to_string(records.size()));
        return verdict;
    }
    const std::vector<Record> post(records.begin() + thresholds.warmup_samples, records.end());
    if (static_cast<int>(post.size()) < thresholds.min_samples) {
        verdict.decidable = false;
        verdict.reasons.push_back("insufficient_samples=" + std::to_string(post.size()));
        return verdict;
    }

    // ---- 曲线通道可用性 ----
    if (!channels.any_curve()) {
        // 连一条曲线都取不到值：本平台只能记「不可判定」，绝不按 0 放行。
        verdict.decidable = false;
        verdict.reasons.push_back("no_curve_channel_available");
        return verdict;
    }
    const Chan curves[] = {Chan::kRss, Chan::kFd, Chan::kThreads, Chan::kHandles, Chan::kChildren,
                           Chan::kZombies};
    for (const Chan chan : curves) {
        if (any_readable(post, chan)) {
            continue;
        }
        if (note_expected_na(verdict, chan)) {
            continue;
        }
        // 本平台本应读得出来，却全程零读数：判定不能给绿。
        verdict.decidable = false;
        verdict.reasons.push_back(std::string("channel_unreadable:") + chan_name(chan));
    }

    // ---- RSS / fd / 线程 / 句柄：增长门限＋单调段 ----
    const long long limits[] = {thresholds.rss_growth_kb, thresholds.fd_growth,
                                thresholds.thread_growth, thresholds.handle_growth};
    const Chan growth_curves[] = {Chan::kRss, Chan::kFd, Chan::kThreads, Chan::kHandles};
    for (std::size_t i = 0; i < 4; ++i) {
        if (!any_readable(post, growth_curves[i])) {
            continue;
        }
        // 容差只给 KiB 量级的内存通道；计数型通道一步一增就该算上升。
        const long long eps = growth_curves[i] == Chan::kRss ? thresholds.monotonic_eps_kb : 0;
        judge_curve(verdict, collect(post, growth_curves[i]), growth_curves[i], limits[i],
                    thresholds.monotonic_run, eps);
    }

    // ---- 残留类：末态相对基线必须回落 ----
    if (any_readable(post, Chan::kChildren)) {
        const Series series = collect(post, Chan::kChildren);
        const long long residue = series.last() - series.head_median();
        if (!series.sparse() && residue > thresholds.children_growth) {
            verdict.reasons.push_back("children_residue=" + std::to_string(series.last()));
        }
        if (series.sparse()) {
            verdict.decidable = false;
            verdict.reasons.push_back("channel_sparse:children");
        }
    }
    if (any_readable(post, Chan::kZombies)) {
        const Series series = collect(post, Chan::kZombies);
        if (!series.sparse() && series.peak() > thresholds.zombie_max) {
            verdict.reasons.push_back("zombie_residue=" + std::to_string(series.peak()));
        }
    }
    {
        const Series series = collect_state(post, Chan::kLiveWindows);
        if (series.last() - series.head_median() > thresholds.live_window_growth) {
            verdict.reasons.push_back("live_window_growth=" + std::to_string(series.last()));
        }
    }
    {
        const Series series = collect_state(post, Chan::kLiveWebviews);
        if (!planes.webview_teardown_decidable) {
            // null 后端关窗不触发平台 closed 回调，槽位永不拆除：该通道的增长
            // 是后端语义而非产品泄漏，只能记不可判定，既不给绿也不误判红。
            verdict.notes.push_back("live_webview_channel_undecidable:backend_without_close_event");
        } else if (series.last() - series.head_median() > thresholds.live_webview_growth) {
            verdict.reasons.push_back("live_webview_growth=" + std::to_string(series.last()));
        }
    }
    {
        const Series series = collect_state(post, Chan::kPending);
        if (series.last() > thresholds.pending_max) {
            verdict.reasons.push_back("pending_requests=" + std::to_string(series.last()));
        }
    }
    {
        const Series series = collect_state(post, Chan::kSubscribers);
        // 订阅净增应回落为 0：正负偏离都算残留。
        if (series.last() > thresholds.subscriber_growth ||
            series.last() < -thresholds.subscriber_growth) {
            verdict.reasons.push_back("subscriber_residue=" + std::to_string(series.last()));
        }
    }

    // ---- 工作负载证据：没跑活的长跑不能算通过 ----
    const Record& last = records.back();
    if (planes.invoke && last.state.invoke_ok == 0) {
        verdict.decidable = false;
        verdict.reasons.push_back("no_invoke_evidence");
    }
    if (planes.event && last.state.events == 0) {
        verdict.decidable = false;
        verdict.reasons.push_back("no_event_evidence");
    }
    if (planes.window && last.state.churned == 0) {
        verdict.decidable = false;
        verdict.reasons.push_back("no_window_evidence");
    }
    if (planes.subprocess && last.state.subproc == 0) {
        verdict.decidable = false;
        verdict.reasons.push_back("no_subprocess_evidence");
    }
    if (last.state.dialog_bad_accept != 0) {
        // 对话框守卫被绕过＝真缺陷，与「资源没涨」同级。
        verdict.reasons.push_back("dialog_unexpected_accept=" +
                                  std::to_string(last.state.dialog_bad_accept));
    }
    if (!planes.dialog) {
        verdict.notes.push_back("plane_dialog_disabled");
    }
    if (!last.state.ui_pumped) {
        // 平台主循环从未执行过投递任务：窗口/对话框面等于没被触碰。
        verdict.decidable = false;
        verdict.reasons.push_back("no_ui_pump");
    }

    verdict.pass = verdict.decidable && verdict.reasons.empty();
    return verdict;
}

}  // namespace fns::soak
