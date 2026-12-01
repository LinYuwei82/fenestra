// 性能基准：内核启动、IPC 命令分发、帧文本往返与常驻内存；超出预算时返回非零。
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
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
#include "fns/kernel/command.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/security.h"
#include "fns/kernel/webview.h"

namespace {

// 预算按 CI 共享机器的保守上限设定，可用 FNS_BENCH_NO_BUDGET=1 跳过判定。
constexpr double kStartupBudgetUs = 5000.0;
constexpr double kDispatchBudgetNs = 5000.0;
constexpr double kWireBudgetNs = 50000.0;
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

}  // namespace

int main() {
    using fns::kernel::CapabilityPolicy;
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::EventBus;
    using fns::kernel::InvokeRequest;
    using fns::kernel::make_kernel_ipc_bridge;
    using clock = std::chrono::steady_clock;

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

    // 分发延迟：绕过文本通道，只统计查表与处理器调用。
    constexpr int kDispatchRounds = 100000;
    for (int i = 0; i < 1000; ++i) {
        (void)bridge->invoke(InvokeRequest{"bench.echo", "warmup"});
    }
    const auto dispatch_begin = clock::now();
    for (int i = 0; i < kDispatchRounds; ++i) {
        (void)bridge->invoke(InvokeRequest{"bench.echo", "payload"});
    }
    const double dispatch_ns =
        std::chrono::duration<double, std::nano>(clock::now() - dispatch_begin).count() /
        kDispatchRounds;

    // 线格式往返：Base64 解码 + 帧解码 + 分发 + 帧编码 + Base64 编码。
    const std::string request = encode_invoke(1, "bench.echo", "payload");
    constexpr int kWireRounds = 20000;
    for (int i = 0; i < 1000; ++i) {
        webview.fire(request);
    }
    const auto wire_begin = clock::now();
    for (int i = 0; i < kWireRounds; ++i) {
        webview.fire(request);
    }
    const double wire_ns =
        std::chrono::duration<double, std::nano>(clock::now() - wire_begin).count() / kWireRounds;

    const double startup_us = measure_startup_us();
    const std::uint64_t rss_kb = current_rss_kb();

    std::printf("fns_bench: startup_us=%.2f dispatch_ns=%.1f wire_ns=%.1f rss_kb=%llu\n",
                startup_us, dispatch_ns, wire_ns, static_cast<unsigned long long>(rss_kb));

    bool skip_budget = false;
#if defined(_MSC_VER)
    {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, "FNS_BENCH_NO_BUDGET") == 0 && value != nullptr) {
            skip_budget = true;
            std::free(value);
        }
    }
#else
    skip_budget = std::getenv("FNS_BENCH_NO_BUDGET") != nullptr;
#endif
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
    if (rss_kb > kRssBudgetKb) {
        std::fprintf(stderr, "budget failed: rss_kb=%llu (limit %llu)\n",
                     static_cast<unsigned long long>(rss_kb),
                     static_cast<unsigned long long>(kRssBudgetKb));
        failed = true;
    }
    if (failed) {
        return 1;
    }
    std::printf("fns_bench: OK\n");
    return 0;
}
