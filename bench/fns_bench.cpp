// 性能基准：内核启动、IPC 命令分发、帧文本往返与常驻内存；超出预算时返回非零。
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <psapi.h>
#elif defined(__APPLE__)
#include <sys/resource.h>
#else
#include <unistd.h>
#endif

#include "fns/ipc/base64.h"
#include "fns/ipc/frame_codec.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/command.h"
#include "fns/kernel/config.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/log.h"
#include "fns/kernel/metrics.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/security.h"
#include "fns/kernel/webview.h"

namespace {

// 预算按 CI 共享机器的保守上限设定，可用 FNS_BENCH_NO_BUDGET=1 跳过判定。
constexpr double kStartupBudgetUs = 5000.0;
constexpr double kDispatchBudgetNs = 5000.0;
constexpr double kWireBudgetNs = 50000.0;
constexpr double kAssetBudgetNs = 20000.0;
constexpr double kConfigBudgetUs = 100.0;
constexpr double kMetricsBudgetNs = 1000.0;
constexpr std::uint64_t kRssBudgetKb = 102400;

class LoopbackWebView final : public fns::kernel::WebView {
   public:
    bool load_url(std::string_view) override { return true; }
    bool load_html(std::string_view) override { return true; }
    void eval(std::string_view) override {}
    void resize(int, int) override {}
    void on_navigation_completed(fns::kernel::NavigationCallback) override {}
    void on_message(fns::kernel::MessageCallback callback) override {
        message_cb_ = std::move(callback);
    }
    void post_text(std::string_view text) override { last_text_ = std::string(text); }
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    void fire(std::string_view text) {
        if (message_cb_) {
            message_cb_(text);
        }
    }

    const std::string& last_text() const { return last_text_; }

   private:
    fns::kernel::MessageCallback message_cb_;
    std::string last_text_;
};

std::string encode_invoke(std::uint32_t id, std::string_view method, std::string_view payload) {
    const fns::ipc::FrameView frame{
        fns::ipc::FrameType::Invoke, 0, id, method,
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(payload.data()),
                                   payload.size())};
    std::vector<std::byte> buffer(fns::ipc::encoded_size(frame));
    const auto written = fns::ipc::encode(buffer, frame);
    if (!written) {
        return {};
    }
    return fns::ipc::base64_encode(
        std::span<const std::byte>(buffer.data(), static_cast<std::size_t>(*written)));
}

std::uint64_t current_rss_kb() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) == 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(counters.WorkingSetSize / 1024);
#elif defined(__APPLE__)
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(usage.ru_maxrss / 1024);
#else
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.rfind("VmRSS:", 0) == 0) {
            return std::strtoull(line.c_str() + 6, nullptr, 10);
        }
    }
    return 0;
#endif
}

double measure_startup_us() {
    using clock = std::chrono::steady_clock;
    constexpr int kRounds = 100;
    const auto begin = clock::now();
    for (int i = 0; i < kRounds; ++i) {
        fns::kernel::RuntimeConfig config;
        config.start_url = "about:blank";
        fns::kernel::Runtime runtime(config, fns::kernel::make_null_platform());
        if (!runtime.initialize()) {
            return -1.0;
        }
        (void)runtime.run();
    }
    const auto elapsed = std::chrono::duration<double, std::micro>(clock::now() - begin).count();
    return elapsed / kRounds;
}

// 重复采样取中位数，降低共享 CI 机器上的抖动对预算判定的影响。
template <class Fn>
double median_sample(Fn&& sample) {
    constexpr int kSamples = 5;
    std::vector<double> values;
    values.reserve(kSamples);
    for (int i = 0; i < kSamples; ++i) {
        values.push_back(sample());
    }
    std::sort(values.begin(), values.end());
    return values[kSamples / 2];
}

// 资源读取：64 KiB 内存资源，覆盖查找与拷贝路径。
double measure_asset_ns() {
    std::map<std::string, std::string> files;
    files.emplace("index.html", std::string(1024, 'a'));
    files.emplace("app.js", std::string(64 * 1024, 'b'));
    const auto provider = fns::kernel::make_memory_asset_provider(std::move(files));
    constexpr int kRounds = 20000;
    const auto begin = std::chrono::steady_clock::now();
    std::size_t total = 0;
    for (int i = 0; i < kRounds; ++i) {
        const auto content = provider->load("app.js");
        total += content ? content->size() : 0;
    }
    const auto elapsed =
        std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - begin).count();
    return total == 0 ? -1.0 : elapsed / kRounds;
}

// 配置解析：固定小配置文本，覆盖分节、字符串与整数解析。
double measure_config_us() {
    constexpr std::string_view kSample =
        "[app]\nname = \"Bench\"\nversion = \"1.0.0\"\n"
        "[window]\ntitle = \"Bench\"\nwidth = 1280\nheight = 800\nresizable = true\n"
        "[build]\nfrontend_dir = \"frontend\"\nentry = \"index.html\"\ndev_reload = false\n";
    constexpr int kRounds = 5000;
    const auto begin = std::chrono::steady_clock::now();
    std::size_t parsed = 0;
    for (int i = 0; i < kRounds; ++i) {
        const auto config = fns::kernel::parse_app_config(kSample);
        parsed += config.has_value() ? 1 : 0;
    }
    const auto elapsed =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count();
    return parsed == 0 ? -1.0 : elapsed / kRounds;
}

// 指标写入：全局互斥保护的计数器自增。
double measure_metrics_ns() {
    auto& stats = fns::kernel::metrics();
    stats.reset();
    constexpr int kRounds = 100000;
    const auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < kRounds; ++i) {
        stats.increment("bench.ops");
    }
    const auto elapsed =
        std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - begin).count();
    const bool ok = stats.counter("bench.ops") == kRounds;
    stats.reset();
    return ok ? elapsed / kRounds : -1.0;
}

// 对照通道（perf-gate-history-median.md §3.2）：与 asset 同量纲的 64 KiB 纯
// memcpy，不经任何 kernel 代码。runner 池级慢窗对两通道等比放大，真实回归只
// 放大 asset——bench_history.py 据 asset/ctrl 比值做历史中值判据，环境豁免
// 自动成立。不计预算，只输出。
double measure_ctrl_memcpy_ns() {
    std::vector<char> src(64 * 1024, 'c');
    std::vector<char> dst(64 * 1024, '\0');
    constexpr int kRounds = 20000;
    const auto begin = std::chrono::steady_clock::now();
    std::size_t sink = 0;
    for (int i = 0; i < kRounds; ++i) {
        std::memcpy(dst.data(), src.data(), dst.size());
        sink += static_cast<std::size_t>(dst[i & (64 * 1024 - 1)]);
    }
    const auto elapsed =
        std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - begin).count();
    return sink == 0 ? -1.0 : elapsed / kRounds;
}

std::string env_value(const char* name) {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    std::string result;
    if (_dupenv_s(&value, &length, name) == 0 && value != nullptr) {
        result = value;
        std::free(value);
    }
    return result;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string();
#endif
}

}  // namespace

int main() {
    using fns::kernel::CapabilityPolicy;
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::EventBus;
    using fns::kernel::InvokeRequest;
    using fns::kernel::make_kernel_ipc_bridge;
    using clock = std::chrono::steady_clock;

    // 启动基准会创建大量 Runtime，压掉 info 日志避免干扰计时与输出。
    fns::kernel::set_log_level(fns::kernel::LogLevel::Warn);

    CommandRegistry commands;
    (void)commands.add(CommandDescriptor{
        .name = "bench.echo",
        .capability = "",
        .exec_on = fns::kernel::ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [](std::string_view payload) { return std::string(payload); }});

    CapabilityPolicy security;
    EventBus events;
    LoopbackWebView webview;
    const auto bridge = make_kernel_ipc_bridge(commands, security, events, webview);

    // 分发延迟：绕过文本通道，只统计查表与处理器调用；多次采样取中位数。
    constexpr int kDispatchRounds = 100000;
    for (int i = 0; i < 1000; ++i) {
        (void)bridge->invoke(InvokeRequest{"bench.echo", "warmup"});
    }
    const double dispatch_ns = median_sample([&] {
        const auto begin = clock::now();
        for (int i = 0; i < kDispatchRounds; ++i) {
            (void)bridge->invoke(InvokeRequest{"bench.echo", "payload"});
        }
        return std::chrono::duration<double, std::nano>(clock::now() - begin).count() /
               kDispatchRounds;
    });

    // 线格式往返：Base64 解码 + 帧解码 + 分发 + 帧编码 + Base64 编码。
    const std::string request = encode_invoke(1, "bench.echo", "payload");
    constexpr int kWireRounds = 20000;
    for (int i = 0; i < 1000; ++i) {
        webview.fire(request);
    }
    const double wire_ns = median_sample([&] {
        const auto begin = clock::now();
        for (int i = 0; i < kWireRounds; ++i) {
            webview.fire(request);
        }
        return std::chrono::duration<double, std::nano>(clock::now() - begin).count() / kWireRounds;
    });

    const double startup_us = measure_startup_us();
    const double asset_ns = median_sample(measure_asset_ns);
    const double ctrl_memcpy_ns = median_sample(measure_ctrl_memcpy_ns);
    const double config_us = median_sample(measure_config_us);
    const double metrics_ns = median_sample(measure_metrics_ns);
    const std::uint64_t rss_kb = current_rss_kb();

    std::printf(
        "fns_bench: startup_us=%.2f dispatch_ns=%.1f wire_ns=%.1f asset_ns=%.1f config_us=%.2f "
        "metrics_ns=%.1f rss_kb=%llu ctrl_memcpy_ns=%.1f\n",
        startup_us, dispatch_ns, wire_ns, asset_ns, config_us, metrics_ns,
        static_cast<unsigned long long>(rss_kb), ctrl_memcpy_ns);

    // FNS_BENCH_NO_BUDGET=1 沿用（全跳过）；FNS_BENCH_BUDGET=off＝超阈只告警
    // 不影响退出码（CI perf job 用，拦截判据移交 bench_history.py 历史中值）。
    const bool skip_budget = !env_value("FNS_BENCH_NO_BUDGET").empty();
    const bool warn_only_budget = env_value("FNS_BENCH_BUDGET") == "off";
    if (skip_budget) {
        return 0;
    }

    bool failed = false;
    if (startup_us < 0.0 || startup_us > kStartupBudgetUs) {
        std::fprintf(stderr, "budget failed: startup_us=%.2f (limit %.2f)\n", startup_us,
                     kStartupBudgetUs);
        failed = true;
    }
    if (dispatch_ns > kDispatchBudgetNs) {
        std::fprintf(stderr, "budget failed: dispatch_ns=%.1f (limit %.1f)\n", dispatch_ns,
                     kDispatchBudgetNs);
        failed = true;
    }
    if (wire_ns > kWireBudgetNs) {
        std::fprintf(stderr, "budget failed: wire_ns=%.1f (limit %.1f)\n", wire_ns, kWireBudgetNs);
        failed = true;
    }
    if (asset_ns < 0.0 || asset_ns > kAssetBudgetNs) {
        std::fprintf(stderr, "budget failed: asset_ns=%.1f (limit %.1f)\n", asset_ns,
                     kAssetBudgetNs);
        failed = true;
    }
    if (config_us < 0.0 || config_us > kConfigBudgetUs) {
        std::fprintf(stderr, "budget failed: config_us=%.2f (limit %.2f)\n", config_us,
                     kConfigBudgetUs);
        failed = true;
    }
    if (metrics_ns < 0.0 || metrics_ns > kMetricsBudgetNs) {
        std::fprintf(stderr, "budget failed: metrics_ns=%.1f (limit %.1f)\n", metrics_ns,
                     kMetricsBudgetNs);
        failed = true;
    }
    if (rss_kb > kRssBudgetKb) {
        std::fprintf(stderr, "budget failed: rss_kb=%llu (limit %llu)\n",
                     static_cast<unsigned long long>(rss_kb),
                     static_cast<unsigned long long>(kRssBudgetKb));
        failed = true;
    }
    if (failed) {
        if (warn_only_budget) {
            std::fprintf(stderr, "fns_bench: 预算超阈（FNS_BENCH_BUDGET=off 仅告警）\n");
            return 0;
        }
        return 1;
    }
    std::printf("fns_bench: OK\n");
    return 0;
}
