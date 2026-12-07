// Windows 资源泄漏探针：
//   1) windows  <N>  重复创建/销毁窗口；
//   2) ipc      <N>  反复 invoke，混合超时与取消，检查请求表与线程池回收；
//   3) reload   <N>  同一 WebView 反复加载（重载循环）；
//   4) recreate <N>  反复重建 WebView（等价崩溃重启，检查环境/控制器释放）；
//   5) cmds     <N>  shell.execute/spawn/kill＋http.fetch（环回 server）混合循环，
//      检查子进程句柄、kill 注册表与传输句柄不随轮次增长（#9 WP4）。
// 每次采样输出内核句柄、GDI/USER 对象、私有字节、工作集与子进程数曲线。
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "../platform_factory.h"
#include "fns/ipc/base64.h"
#include "fns/ipc/frame_codec.h"
#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
#include "fns/kernel/event.h"
#include "fns/kernel/http_commands.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/security.h"
#include "fns/kernel/shell_commands.h"
#include "fns/kernel/webview.h"
#include "local_http_server.h"

namespace {

using namespace std::chrono_literals;

struct Sample {
    int iter = 0;
    DWORD handles = 0;   // 内核句柄（GetProcessHandleCount）
    DWORD gdi = 0;       // GDI 对象
    DWORD user = 0;      // USER 对象
    std::size_t private_bytes = 0;
    std::size_t working_set = 0;
    DWORD children = 0;  // 直接子进程数（WebView2 浏览器/渲染进程）
};

DWORD count_children() {
    const DWORD self = GetCurrentProcessId();
    DWORD count = 0;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return 0;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry) != FALSE) {
        do {
            if (entry.th32ParentProcessID == self) {
                ++count;
            }
        } while (Process32NextW(snapshot, &entry) != FALSE);
    }
    CloseHandle(snapshot);
    return count;
}

Sample take_sample(int iter) {
    Sample s;
    s.iter = iter;
    (void)GetProcessHandleCount(GetCurrentProcess(), &s.handles);
    s.gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    s.user = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    PROCESS_MEMORY_COUNTERS_EX info{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info),
                             sizeof(info)) != FALSE) {
        s.private_bytes = static_cast<std::size_t>(info.PrivateUsage);
        s.working_set = static_cast<std::size_t>(info.WorkingSetSize);
    }
    s.children = count_children();
    return s;
}

void print_sample(const Sample& s, const Sample& base) {
    std::printf(
        "iter=%-4d handles=%5lu (%+ld) gdi=%4lu user=%4lu children=%3lu private=%7.2fMB "
        "ws=%7.2fMB\n",
        s.iter, static_cast<unsigned long>(s.handles),
        static_cast<long>(s.handles) - static_cast<long>(base.handles),
        static_cast<unsigned long>(s.gdi), static_cast<unsigned long>(s.user),
        static_cast<unsigned long>(s.children),
        static_cast<double>(s.private_bytes) / (1024.0 * 1024.0),
        static_cast<double>(s.working_set) / (1024.0 * 1024.0));
}

void sleep_ms(unsigned ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

int mode_windows(int iterations) {
    auto platform = fns::kernel::make_win32_platform();
    const Sample base = take_sample(0);
    print_sample(base, base);
    const int step = iterations <= 10 ? 1 : iterations / 10;
    for (int i = 1; i <= iterations; ++i) {
        fns::kernel::WindowOptions options;
        options.title = "Leak Probe";
        options.width = 320;
        options.height = 200;
        auto created = platform->create_window(options);
        if (!created.has_value()) {
            std::fprintf(stderr, "create_window failed at %d\n", i);
            return 1;
        }
        created->reset();  // 立即销毁
        if (i % step == 0 || i == iterations) {
            print_sample(take_sample(i), base);
        }
    }
    // 给消息队列一个清空窗口，避免残留 WM_QUIT 干扰后续模式。
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    }
    return 0;
}

std::string encode_frame(fns::ipc::FrameType type, std::uint32_t id, std::string_view method,
                         std::string_view payload) {
    const fns::ipc::FrameView frame{
        type, 0, id, method,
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

// 假 WebView：只统计下行帧数量，用于驱动真实 IPC 桥。
class CountingWebView final : public fns::kernel::WebView {
   public:
    bool load_url(std::string_view) override { return true; }
    bool load_html(std::string_view) override { return true; }
    void eval(std::string_view) override {}
    void resize(int, int) override {}
    void on_navigation_completed(fns::kernel::NavigationCallback) override {}
    void on_message(fns::kernel::MessageCallback callback) override {
        message_cb_ = std::move(callback);
    }
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    void post_text(std::string_view) override { frames_.fetch_add(1); }
    void fire(std::string_view raw) {
        if (message_cb_) {
            message_cb_(raw);
        }
    }

   private:
    fns::kernel::MessageCallback message_cb_;
    std::atomic<int> frames_{0};
};

int mode_ipc(int iterations) {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::ExecOn;

    CommandRegistry commands;
    (void)commands.add(CommandDescriptor{
        .name = "leak.echo",
        .capability = "",
        .exec_on = ExecOn::Worker,
        .timeout_ms = 2000,
        .one_way = false,
        .serial = false,
        .handler = [](std::string_view payload) -> fns::kernel::Result<std::string> {
            return std::string(payload);
        }});
    (void)commands.add(CommandDescriptor{
        .name = "leak.slow",
        .capability = "",
        .exec_on = ExecOn::Worker,
        .timeout_ms = 5,
        .one_way = false,
        .serial = false,
        .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
            sleep_ms(15);
            return std::string("late");
        }});
    (void)commands.add(CommandDescriptor{
        .name = "leak.cancel",
        .capability = "",
        .exec_on = ExecOn::Worker,
        .timeout_ms = 5000,
        .one_way = false,
        .serial = true,
        .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
            sleep_ms(10);
            return std::string("late");
        }});

    CountingWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    CommandExecutor executor(4);
    auto bridge =
        fns::kernel::make_kernel_ipc_bridge(commands, security, events, webview, &executor, {});

    const Sample base = take_sample(0);
    print_sample(base, base);
    const int step = iterations <= 10 ? 1 : iterations / 10;
    std::uint32_t next_id = 1;
    for (int i = 1; i <= iterations; ++i) {
        const std::uint32_t echo_id = next_id++;
        const std::uint32_t slow_id = next_id++;
        const std::uint32_t cancel_id = next_id++;
        webview.fire(encode_frame(fns::ipc::FrameType::Invoke, echo_id, "leak.echo", "ping"));
        webview.fire(encode_frame(fns::ipc::FrameType::Invoke, slow_id, "leak.slow", ""));
        webview.fire(encode_frame(fns::ipc::FrameType::Invoke, cancel_id, "leak.cancel", ""));
        webview.fire(encode_frame(fns::ipc::FrameType::Cancel, cancel_id, "", ""));
        if (i % step == 0 || i == iterations) {
            // 等一批超时与取消回到终态，采样点反映稳定后的驻留资源。
            sleep_ms(60);
            print_sample(take_sample(i), base);
        }
    }
    // 收尾：等待请求表清空；若仍有残留说明存在泄漏。
    for (int spin = 0; spin < 100 && executor.pending_count() != 0; ++spin) {
        sleep_ms(20);
    }
    std::printf("ipc pending_after=%zu\n", executor.pending_count());
    executor.stop();
    bridge.reset();
    return executor.pending_count() == 0 ? 0 : 2;
}

// cmds 模式（#9 WP4）：每轮 execute＋fetch＋spawn→kill，采样看子进程数、
// 内核句柄与私有字节的稳态；kill 注册表残留直接以 children 不回基线暴露。
int mode_cmds(int iterations) {
    constexpr const char* kCmd = "C:\\Windows\\System32\\cmd.exe";
    fns::kernel::CommandRegistry registry;
    fns::kernel::ShellOptions shell_options;
    shell_options.programs.push_back(fns::kernel::ShellProgram{
        .name = "echo", .path = kCmd, .arg_template = {"/c", "echo", "{0}"}});
    shell_options.programs.push_back(fns::kernel::ShellProgram{
        .name = "hold", .path = kCmd, .arg_template = {"/c", "ping", "-n", "6", "127.0.0.1"}});
    (void)fns::kernel::register_shell_commands(registry, shell_options);

    fns_test_support::LocalHttpServer server;
    if (!server.ok()) {
        std::fprintf(stderr, "local http server failed to listen\n");
        return 1;
    }
    fns_test_support::RouteSpec route;
    route.body = std::string(4096, 'p');
    server.add_route("/ping", route);
    fns::kernel::HttpCommandOptions http_options;
    http_options.allowed_hosts = {"http://127.0.0.1:" + std::to_string(server.port())};
    (void)fns::kernel::register_http_commands(registry, http_options);

    const std::string fetch_payload = "{\"url\":\"" + server.url("/ping") + "\"}";
    // 暖机一轮再定基线（与 reload/recreate 的「第 2 轮基线」同设计）：首次真实请求
    // 触发 WinHTTP 进程级一次性初始化（真机实测 ~+55 handles，bisect-rawreqreuse.log
    // 单会话复用 k=0.00＝非泄漏）。基线若留在 iter0，该一次性成本必超阈值 32＝假红。
    (void)registry.invoke("shell.execute", R"({"program":"echo","args":["/c","echo","ok"]})");
    (void)registry.invoke("http.fetch", fetch_payload);
    auto warm_spawn =
        registry.invoke("shell.spawn", R"({"program":"hold","args":["/c","ping","-n","6","127.0.0.1"]})");
    if (warm_spawn.has_value()) {
        const std::size_t at = warm_spawn->find("\"pid\":");
        if (at != std::string::npos) {
            const long long warm_pid = std::strtoll(warm_spawn->c_str() + at + 6, nullptr, 10);
            (void)registry.invoke("shell.kill", "{\"pid\":" + std::to_string(warm_pid) + "}");
        }
    }
    sleep_ms(300);  // 暖机轮 execute/spawn 的回执与子进程句柄回收先落定。
    const Sample base = take_sample(0);
    print_sample(base, base);
    const int step = iterations <= 10 ? 1 : iterations / 10;
    for (int i = 1; i <= iterations; ++i) {
        // 模板匹配＝调用方逐字带上字面段（match_arg_template 契约，§白名单口径）：
        // echo 桩模板 {"/c","echo","{0}"}→args 须 3 段且前两段逐字相等。
        auto echo =
            registry.invoke("shell.execute", R"({"program":"echo","args":["/c","echo","ok"]})");
        if (!echo.has_value()) {
            std::fprintf(stderr, "shell.execute failed at %d: code=%s detail=%s\n", i,
                         std::string(fns::kernel::status_name(echo.error().code)).c_str(),
                         echo.error().detail.c_str());
            return 1;
        }
        auto fetch = registry.invoke("http.fetch", fetch_payload);
        if (!fetch.has_value()) {
            std::fprintf(stderr, "http.fetch failed at %d: code=%s detail=%s\n", i,
                         std::string(fns::kernel::status_name(fetch.error().code)).c_str(),
                         fetch.error().detail.c_str());
            return 1;
        }
        // hold 桩模板全字面段（无占位）→args 须逐字给满 5 段。
        auto spawn = registry.invoke(
            "shell.spawn", R"({"program":"hold","args":["/c","ping","-n","6","127.0.0.1"]})");
        if (!spawn.has_value()) {
            std::fprintf(stderr, "shell.spawn failed at %d: code=%s detail=%s\n", i,
                         std::string(fns::kernel::status_name(spawn.error().code)).c_str(),
                         spawn.error().detail.c_str());
            return 1;
        }
        const std::size_t pid_at = spawn->find("\"pid\":");
        long long pid = 0;
        if (pid_at != std::string::npos) {
            pid = std::strtoll(spawn->c_str() + pid_at + 6, nullptr, 10);
        }
        auto kill = registry.invoke("shell.kill", "{\"pid\":" + std::to_string(pid) + "}");
        if (!kill.has_value()) {
            std::fprintf(stderr, "shell.kill failed at %d: code=%s detail=%s\n", i,
                         std::string(fns::kernel::status_name(kill.error().code)).c_str(),
                         kill.error().detail.c_str());
            return 1;
        }
        if (i % step == 0 || i == iterations) {
            sleep_ms(500);  // 让被杀子进程退出回执与句柄回收落定。
            print_sample(take_sample(i), base);
        }
    }
    sleep_ms(1500);
    const Sample last = take_sample(iterations + 1);
    print_sample(last, base);
    const long handles_delta =
        static_cast<long>(last.handles) - static_cast<long>(base.handles);
    const long long byte_growth = static_cast<long long>(last.private_bytes) -
                                  static_cast<long long>(base.private_bytes);
    const long children_delta =
        static_cast<long>(last.children) - static_cast<long>(base.children);
    std::printf("cmds steady: handles=%+ld children=%+ld private=%+lld bytes\n", handles_delta,
                children_delta, byte_growth);
    if (children_delta != 0 || handles_delta > 32 || byte_growth > 24LL * 1024 * 1024) {
        std::printf("leak_probe: FAIL (cmd plane growth)\n");
        return 2;
    }
    return 0;
}

const char* kProbeHtml =
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>probe</title></head>"
    "<body><h1>leak probe</h1></body></html>";

struct WebViewDriver {
    fns::kernel::Runtime* runtime = nullptr;
    int target = 0;
    int cycles = 0;
    bool recreate = false;
    Sample base;
    std::vector<Sample> samples;
};

void record(WebViewDriver& driver) { driver.samples.push_back(take_sample(driver.cycles)); }

void on_navigation(WebViewDriver& driver, bool ok) {
    (void)ok;
    ++driver.cycles;
    record(driver);
    if (driver.cycles >= driver.target) {
        driver.runtime->quit();
        return;
    }
    fns::kernel::Runtime* runtime = driver.runtime;
    // 不在 WebView 自身回调栈内销毁后端对象，统一切回主线程执行。
    runtime->platform().post([&driver, runtime] {
        if (!driver.recreate) {
            if (auto* view = runtime->webview()) {
                (void)view->load_html(kProbeHtml);
            }
            return;
        }
        (void)runtime->restart_webview(0);
        if (auto* view = runtime->webview()) {
            view->on_navigation_completed(
                [&driver](bool ok2) { on_navigation(driver, ok2); });
        }
    });
}

int run_webview_mode(int iterations, bool recreate) {
    fns::kernel::RuntimeConfig config;
    config.window.title = "Leak Probe WebView";
    config.window.width = 480;
    config.window.height = 320;
    config.start_html = kProbeHtml;
    config.webview_max_restarts = static_cast<unsigned>(iterations) + 5;

    fns::kernel::Runtime runtime(config, fns::examples::make_host_platform());
    WebViewDriver driver;
    driver.runtime = &runtime;
    driver.target = iterations;
    driver.recreate = recreate;
    driver.base = take_sample(0);

    const bool initialized = runtime.initialize();
    if (!initialized || runtime.webview() == nullptr) {
        std::fprintf(stderr, "webview mode: initialize failed\n");
        return 1;
    }
    print_sample(driver.base, driver.base);
    runtime.webview()->on_navigation_completed(
        [&driver](bool ok) { on_navigation(driver, ok); });
    (void)runtime.run();

    for (const Sample& s : driver.samples) {
        print_sample(s, driver.base);
    }
    const Sample last = driver.samples.empty() ? driver.base : driver.samples.back();
    std::printf("cycles=%d handles_delta=%ld children_delta=%ld\n", driver.cycles,
                static_cast<long>(last.handles) - static_cast<long>(driver.base.handles),
                static_cast<long>(last.children) - static_cast<long>(driver.base.children));
    if (driver.cycles < iterations) {
        return 3;
    }
    // 稳定性判定：以第 2 轮为暖机基线，后续轮次的句柄与私有字节不得持续增长。
    if (driver.samples.size() >= 4) {
        const Sample& warm = driver.samples[1];
        const long handle_growth =
            static_cast<long>(last.handles) - static_cast<long>(warm.handles);
        const long long byte_growth = static_cast<long long>(last.private_bytes) -
                                      static_cast<long long>(warm.private_bytes);
        std::printf("steady_growth: handles=%+ld private=%+lld bytes\n", handle_growth,
                    byte_growth);
        if (handle_growth > 8 || byte_growth > 24LL * 1024 * 1024) {
            std::printf("leak_probe: FAIL (growth exceeds threshold)\n");
            return 2;
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: leak_probe <windows|ipc|reload|recreate|cmds> <iterations>\n");
        return 64;
    }
    const std::string mode = argv[1];
    const int iterations = std::max(1, std::atoi(argv[2]));
    if (mode == "windows") {
        return mode_windows(iterations);
    }
    if (mode == "ipc") {
        return mode_ipc(iterations);
    }
    if (mode == "reload") {
        return run_webview_mode(iterations, false);
    }
    if (mode == "recreate") {
        return run_webview_mode(iterations, true);
    }
    if (mode == "cmds") {
        return mode_cmds(iterations);
    }
    std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
    return 64;
}
