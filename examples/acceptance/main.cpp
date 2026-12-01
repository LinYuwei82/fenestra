// Windows 真机验收：单实例转发、崩溃恢复、无障碍 UIA 与异步 IPC 的真实进程行为。
// 每个模式把结构化结果写入 --result 指定的 JSON Lines 文件，供驱动脚本断言。
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "../platform_factory.h"
#include "fns/frontend/ipc_client.h"
#include "fns/kernel/runtime.h"
#include "page.h"
#include "support.h"
#include "uia_probe_win32.h"

namespace {

namespace fs = std::filesystem;
using fns::examples::acceptance::field;
using fns::examples::acceptance::Options;
using fns::examples::acceptance::parse_fields;
using fns::examples::acceptance::parse_options;
using fns::examples::acceptance::Recorder;
using fns::kernel::CommandDescriptor;
using fns::kernel::ExecOn;
using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;

struct SharedEvents {
    std::mutex mutex;
    bool forwarded = false;
    bool deep_link = false;
    std::string forwarded_payload;
    std::string deep_link_payload;
    bool recovered = false;
    std::string recovered_payload;
};

struct AsyncState {
    std::mutex mutex;
    std::string page_payload;
    bool page_done = false;
    fns::examples::acceptance::UiaProbeResult uia;
    std::atomic<bool> finished{false};
};

void register_async_commands(Runtime& runtime, AsyncState& state, Recorder& recorder,
                             const Options& options, std::function<void()> finish) {
    const bool added =
        runtime.commands().add(
            CommandDescriptor{.name = "acc.sync_thread",
                              .exec_on = ExecOn::Worker,
                              .timeout_ms = 5000,
                              .sync_ok = true,
                              .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
                                  return std::to_string(GetCurrentThreadId());
                              }}) &&
        runtime.commands().add(
            CommandDescriptor{.name = "acc.worker_thread",
                              .exec_on = ExecOn::Worker,
                              .timeout_ms = 5000,
                              .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
                                  std::this_thread::sleep_for(std::chrono::milliseconds(30));
                                  return std::to_string(GetCurrentThreadId());
                              }}) &&
        runtime.commands().add(
            CommandDescriptor{.name = "acc.timeout",
                              .exec_on = ExecOn::Worker,
                              .timeout_ms = 100,
                              .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
                                  std::this_thread::sleep_for(std::chrono::milliseconds(400));
                                  return std::string("late");
                              }}) &&
        runtime.commands().add(
            CommandDescriptor{.name = "acc.cancel",
                              .exec_on = ExecOn::Worker,
                              .timeout_ms = 10000,
                              .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
                                  std::this_thread::sleep_for(std::chrono::milliseconds(400));
                                  return std::string("late");
                              }}) &&
        runtime.commands().add(CommandDescriptor{
            .name = "acc.report",
            .exec_on = ExecOn::Main,
            .timeout_ms = 30000,
            .handler = [&runtime, &state, &recorder, &options,
                        finish](std::string_view payload) -> fns::kernel::Result<std::string> {
                {
                    const std::lock_guard<std::mutex> lock(state.mutex);
                    state.page_payload = std::string(payload);
                    state.page_done = true;
                }
                recorder.state("page_report", std::string(payload));
                // UIA 调用可能阻塞，放到独立线程，结果经平台主线程回到 UI。
                std::thread([&runtime, &state, &recorder, &options, finish] {
                    auto probe = fns::examples::acceptance::probe_window(options.webview_name);
                    runtime.platform().post(
                        [&state, &recorder, probe = std::move(probe), finish]() mutable {
                            {
                                const std::lock_guard<std::mutex> lock(state.mutex);
                                state.uia = std::move(probe);
                            }
                            finish();
                        });
                }).detach();
                return std::string("ok");
            }});
    if (!added) {
        recorder.state("command_registration_failed");
    }
}

void finish_async(Runtime& runtime, AsyncState& state, Recorder& recorder, const Options& options,
                  DWORD ui_thread) {
    if (state.finished.exchange(true)) {
        return;
    }
    std::string page;
    fns::examples::acceptance::UiaProbeResult uia;
    {
        const std::lock_guard<std::mutex> lock(state.mutex);
        page = state.page_payload;
        uia = state.uia;
    }
    const auto fields = parse_fields(page);
    const std::string ui = std::to_string(ui_thread);
    recorder.artifact("ui_thread", ui);
    recorder.check("async.page_report", !page.empty(), page);
    recorder.check("async.sync_same_thread", field(fields, "sync") == ui, field(fields, "sync"));
    recorder.check("async.worker_other_thread",
                   !field(fields, "worker").empty() && field(fields, "worker") != ui,
                   field(fields, "worker"));
    recorder.check("async.timeout_rejects", field(fields, "timeout") == "TimeoutError:timed_out",
                   field(fields, "timeout"));
    recorder.check("async.cancel_rejects", field(fields, "cancel") == "AbortError:cancelled",
                   field(fields, "cancel"));

    const bool high_contrast = runtime.accessibility_preferences().high_contrast;
    const std::string expected_hc = high_contrast ? "true" : "false";
    recorder.check("a11y.high_contrast_injected", field(fields, "highContrast") == expected_hc,
                   field(fields, "highContrast"));
    recorder.check("a11y.high_contrast_data_attr", field(fields, "dataHC") == expected_hc,
                   field(fields, "dataHC"));
    recorder.check("a11y.page_name", field(fields, "name") == options.a11y_name,
                   field(fields, "name"));
    recorder.check("a11y.page_aria_label", field(fields, "ariaLabel") == options.webview_name,
                   field(fields, "ariaLabel"));
    recorder.check("a11y.page_role", field(fields, "role") == "window", field(fields, "role"));

    recorder.check("uia.probe", uia.ok, uia.error);
    recorder.check("uia.window_name", uia.ok && uia.window_name == options.a11y_name,
                   uia.window_name);
    std::string samples;
    for (const std::string& name : uia.sample_names) {
        if (!samples.empty()) {
            samples += " | ";
        }
        samples += name;
    }
    recorder.artifact("uia.document_name", uia.document_name);
    recorder.artifact("uia.sample_names", samples);
    recorder.check("uia.webview_name", uia.ok && uia.webview_name_found, uia.document_name);
    recorder.check("uia.foreground", uia.foreground, {}, false);
    recorder.summary("a11y+async");
    runtime.quit();
}

int run_async_mode(Runtime& runtime, Recorder& recorder, const Options& options) {
    AsyncState state;
    const DWORD ui_thread = GetCurrentThreadId();
    auto finish = [&runtime, &state, &recorder, &options, ui_thread] {
        finish_async(runtime, state, recorder, options, ui_thread);
    };
    register_async_commands(runtime, state, recorder, options, finish);

    // 页面脚本未回报时兜底退出，避免驱动脚本无限等待。
    std::jthread watchdog{[&runtime, &state, &recorder](std::stop_token token) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!token.stop_requested() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (token.stop_requested()) {
            return;
        }
        runtime.platform().post([&runtime, &state, &recorder] {
            if (state.finished.exchange(true)) {
                return;
            }
            recorder.check("async.page_report", false, "watchdog timeout");
            recorder.summary("a11y+async timeout");
            runtime.quit();
        });
    }};

    if (!runtime.initialize()) {
        recorder.summary("initialize failed");
        return 2;
    }
    recorder.state("ready");
    const int code = runtime.run();
    watchdog.request_stop();
    return recorder.passed() ? code : 1;
}

int run_instance_mode(Runtime& runtime, Recorder& recorder, SharedEvents& events) {
    if (!runtime.initialize()) {
        if (runtime.instance_state() == fns::kernel::InstanceState::Secondary) {
            recorder.state("secondary");
            recorder.artifact("instance.state", "secondary");
            recorder.summary("secondary forwarded");
            return 0;
        }
        recorder.summary("initialize failed");
        return 2;
    }
    recorder.state("ready");
    std::jthread monitor{[&runtime, &recorder, &events](std::stop_token token) {
        const auto started = std::chrono::steady_clock::now();
        auto deadline = started + std::chrono::seconds(20);
        bool forwarded_seen = false;
        while (!token.stop_requested() && std::chrono::steady_clock::now() < deadline) {
            bool forwarded = false;
            bool deep_link = false;
            {
                const std::lock_guard<std::mutex> lock(events.mutex);
                forwarded = events.forwarded;
                deep_link = events.deep_link;
            }
            if (forwarded && deep_link) {
                break;
            }
            if (forwarded && !forwarded_seen) {
                forwarded_seen = true;
                deadline = std::min(
                    deadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(800));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        runtime.platform().post([&runtime, &recorder, &events] {
            bool forwarded = false;
            bool deep_link = false;
            std::string forwarded_payload;
            std::string deep_link_payload;
            {
                const std::lock_guard<std::mutex> lock(events.mutex);
                forwarded = events.forwarded;
                deep_link = events.deep_link;
                forwarded_payload = events.forwarded_payload;
                deep_link_payload = events.deep_link_payload;
            }
            recorder.check("instance.forwarded", forwarded, forwarded_payload);
            recorder.check("deep_link.opened", deep_link, deep_link_payload);
            recorder.check(
                "instance.forwarded_contains_url",
                forwarded_payload.find("fenestra-accept://open/doc?x=1") != std::string::npos,
                forwarded_payload);
            recorder.check("instance.forwarded_contains_extra",
                           forwarded_payload.find("\"second\"") != std::string::npos,
                           forwarded_payload);
            recorder.check("deep_link.payload",
                           deep_link_payload == "fenestra-accept://open/doc?x=1",
                           deep_link_payload);
            // 激活发生在监听线程回调中；前台切换受桌面会话前台锁影响，单独作为信息记录。
            const auto activation = fns::examples::acceptance::main_window_state();
            recorder.check("instance.window_visible", activation.visible);
            recorder.check("instance.window_restored", activation.found && !activation.iconic);
            recorder.check("instance.foreground", activation.foreground,
                           "foreground-lock may block SetForegroundWindow", false);
            recorder.summary("single-instance");
            runtime.quit();
        });
    }};
    const int code = runtime.run();
    monitor.request_stop();
    return recorder.passed() ? code : 1;
}

int run_crash_mode(Runtime& runtime, Recorder& recorder) {
    if (!runtime.initialize()) {
        recorder.summary("initialize failed");
        return 2;
    }
    recorder.state("ready");
    std::jthread crasher{[](std::stop_token token) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        if (token.stop_requested()) {
            return;
        }
        // 真实访问冲突：走 SetUnhandledExceptionFilter，写 JSON 报告与 minidump。
        volatile int* invalid = nullptr;
        *invalid = 7;
    }};
    const int code = runtime.run();
    crasher.request_stop();
    recorder.summary("crash did not happen");
    return code;
}

int run_recover_mode(Runtime& runtime, Recorder& recorder, const Options& options,
                     SharedEvents& events) {
    if (!runtime.initialize()) {
        recorder.summary("initialize failed");
        return 2;
    }
    recorder.state("ready");
    const auto& crash = runtime.last_crash();
    recorder.check("crash_record.present", crash.has_value());
    if (crash) {
        recorder.artifact("crash.path", crash->path.string());
        recorder.artifact("crash.json", crash->json);
        recorder.check(
            "crash.record_matches_app_id",
            crash->path.filename().string().starts_with("crash-" + options.crash_app_id + "-"),
            crash->path.filename().string());
        recorder.check("crash.record_has_detail",
                       crash->json.find("\"detail\":") != std::string::npos, {});
    }
    bool recovered = false;
    std::string payload;
    {
        const std::lock_guard<std::mutex> lock(events.mutex);
        recovered = events.recovered;
        payload = events.recovered_payload;
    }
    recorder.check("crash.recovered.event", recovered, payload);
    recorder.check("crash.recovered.payload_matches", crash.has_value() && payload == crash->json,
                   {});
    recorder.summary("crash recovery");
    return recorder.passed() ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    // 验收会故意制造访问冲突：抑制 WER/系统错误框，保证 CI 中无人值守退出。
    (void)SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    const Options options = parse_options(argc, argv);
    Recorder recorder(options.result);
    recorder.artifact("mode", options.mode);
    recorder.artifact("exe", fs::path(argv[0]).string());

    SharedEvents events;
    RuntimeConfig config;
    config.window.title = options.a11y_name;
    config.window.width = 900;
    config.window.height = 600;
    config.crash_dump_dir = options.crash_dir;
    config.crash_app_id = options.crash_app_id;
    config.deep_link_scheme = options.deep_link_scheme;
    config.startup_args = options.forwarded;
    config.accessibility.name = options.a11y_name;
    config.accessibility.webview_name = options.webview_name;
    if (options.mode == "primary" || options.mode == "launch") {
        config.single_instance_id = options.instance_id;
    }
    const bool async_page = options.mode == "a11y";
    config.start_html =
        async_page ? fns::examples::acceptance::acceptance_page(fns::frontend::kIpcClientJs)
                   : std::string(
                         "<!doctype html><html><head><meta charset=\"utf-8\">"
                         "<title>Fenestra Acceptance</title></head>"
                         "<body><h1>Fenestra Acceptance</h1></body></html>");

    Runtime runtime(config, fns::examples::make_host_platform());
    // 订阅必须早于 initialize：crash.recovered 与首次深链接都在初始化期间发布。
    (void)runtime.events().subscribe("crash.recovered", [&recorder, &events](std::string_view p) {
        {
            const std::lock_guard<std::mutex> lock(events.mutex);
            events.recovered = true;
            events.recovered_payload = std::string(p);
        }
        recorder.event("crash.recovered", p);
    });
    (void)runtime.events().subscribe("instance.forwarded",
                                     [&recorder, &events](std::string_view p) {
                                         {
                                             const std::lock_guard<std::mutex> lock(events.mutex);
                                             events.forwarded = true;
                                             events.forwarded_payload = std::string(p);
                                         }
                                         recorder.event("instance.forwarded", p);
                                     });
    (void)runtime.events().subscribe("deep_link.opened", [&recorder, &events](std::string_view p) {
        {
            const std::lock_guard<std::mutex> lock(events.mutex);
            events.deep_link = true;
            events.deep_link_payload = std::string(p);
        }
        recorder.event("deep_link.opened", p);
    });

    if (options.mode == "a11y") {
        return run_async_mode(runtime, recorder, options);
    }
    if (options.mode == "primary" || options.mode == "launch") {
        return run_instance_mode(runtime, recorder, events);
    }
    if (options.mode == "crash") {
        return run_crash_mode(runtime, recorder);
    }
    if (options.mode == "recover") {
        return run_recover_mode(runtime, recorder, options, events);
    }
    recorder.summary("unknown mode");
    return 2;
}
