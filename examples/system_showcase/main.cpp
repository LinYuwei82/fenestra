// #8 追赶项 A 真机验收驱动程序：argv 分模式，判据全部落 stdout（SHOWCASE 前缀）
// 与框架 stderr JSONL，供三平台 ssh/脚本回收归档（docs/catchup-window-system.md §4）。
// 不是自动测试（不注册 ctest）：真机档由剧本注入键鼠/探针对拍后落 evidence。
//
// 用法：
//   system_showcase hotkey    --combo "Ctrl+Alt+F12" [--hold 15000]
//   system_showcase autostart --action on|off|get [--app-id X] [--args "..."]
//   system_showcase state     --file PATH [--offscreen] [--corrupt]
//                             [--move x y] [--maximize] [--hold 800]
//   system_showcase frameless [--opaque] [--drag-probe] [--hold 20000]
//   system_showcase focus     [--rounds 3]
//   system_showcase instance  [--id TOKEN] [--arg A ...] [--hold 15000]
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "../platform_factory.h"
#include "fns/kernel/hotkey.h"
#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/state.h"
#include "fns/kernel/status.h"
#include "fns/kernel/window.h"
#include "fns/kernel/window_state.h"

namespace {

using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::Status;
using fns::kernel::WindowState;

std::mutex g_out_mutex;

void emit(std::string_view tag, const std::string& fields) {
    const std::lock_guard<std::mutex> lock(g_out_mutex);
    std::printf("SHOWCASE %s %s\n", std::string(tag).c_str(), fields.c_str());
    std::fflush(stdout);
}

std::string_view status_text(Status status) { return fns::kernel::status_name(status); }

// 收口：先置 quit 旗再 run（「run 未起＝置旗，入口直返 0」契约，platform.h:83-85），
// 让不驻留模式也走正常的 run 收口与析构路径。
void finish(Runtime& runtime) {
    runtime.quit();
    runtime.run();
}

using Argv = std::vector<std::string>;

bool has_flag(const Argv& v, std::string_view name) {
    for (std::size_t k = 1; k < v.size(); ++k) {
        if (v[k] == name) {
            return true;
        }
    }
    return false;
}

std::string opt_value(const Argv& v, std::string_view name, const std::string& fallback) {
    for (std::size_t k = 1; k + 1 < v.size(); ++k) {
        if (v[k] == name) {
            return v[k + 1];
        }
    }
    return fallback;
}

int opt_int(const Argv& v, std::string_view name, int fallback) {
    const std::string raw = opt_value(v, name, "");
    return raw.empty() ? fallback : std::atoi(raw.c_str());
}

// 取消式看门狗：hold_ms 后经 Platform::quit 收口（跨线程契约＝fire-and-forget，
// platform.h:140-142 与 :83-85）；主流程结束时 notify 提前唤醒并 join。
class HoldQuit {
   public:
    HoldQuit(Runtime& runtime, int hold_ms) {
        thread_ = std::thread([this, &runtime, hold_ms] {
            std::unique_lock<std::mutex> lock(mutex_);
            if (cv_.wait_for(lock, std::chrono::milliseconds(hold_ms),
                             [this] { return cancelled_; })) {
                return;
            }
            lock.unlock();
            runtime.quit();
        });
    }
    ~HoldQuit() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            cancelled_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

   private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool cancelled_ = false;
    std::thread thread_;
};

// showcase 可见内容：圆角半透明面板＋顶部标题条，用于同时呈现「无边框（无 OS
// 标题栏）＋透明（圆角外透出桌面）」。frameless 证据截图依赖此内容。
std::string showcase_html(std::string_view label) {
    return std::string("<!doctype html><html><head><meta charset=\"utf-8\"><style>"
                       "html,body{margin:0;background:transparent;height:100%;}"
                       ".panel{margin:14px;height:calc(100% - 28px);border-radius:18px;"
                       "background:rgba(30,140,90,0.75);color:#fff;font:16px/1.4 system-ui;"
                       "box-shadow:0 8px 24px rgba(0,0,0,0.35);overflow:hidden;}"
                       ".bar{height:40px;background:rgba(0,0,0,0.28);}"
                       ".body{padding:16px;}</style></head><body><div class=\"panel\">"
                       "<div class=\"bar\"></div><div class=\"body\"><b>") +
           std::string(label) + "</b></div></div></body></html>";
}

// ---------------- hotkey ----------------

int mode_hotkey(const Argv& v) {
    const std::string combo = opt_value(v, "--combo", "Ctrl+Alt+F12");
    const int hold_ms = opt_int(v, "--hold", 15000);

    const std::optional<fns::kernel::HotkeyCombo> parsed = fns::kernel::parse_hotkey_combo(combo);
    emit("PARSE",
         "combo=\"" + combo + "\" ok=" + (parsed.has_value() ? "1" : "0") + " norm=\"" +
             (parsed.has_value() ? fns::kernel::format_hotkey_combo(*parsed) : std::string()) +
             "\"");
    if (!parsed.has_value()) {
        return 1;
    }

    RuntimeConfig config;
    config.window.title = "FNS Hotkey Showcase";
    config.window.width = 640;
    config.window.height = 400;
    config.app_id = "fns-system-showcase";
    config.start_url.clear();

    Runtime runtime(config, fns::examples::make_host_platform());
    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }
    emit("SUPPORTED", "hotkey=" + std::string(runtime.hotkey_supported() ? "1" : "0"));

    std::atomic<int> hits{0};
    const Status registered = runtime.register_hotkey("showcase-1", combo, [&hits, &combo] {
        const int seq = ++hits;
        emit("HIT", "seq=" + std::to_string(seq) + " combo=\"" + combo + "\"");
    });
    emit("REGISTER", "id=\"showcase-1\" status=" + std::string(status_text(registered)));
    emit("LIST", "count=" + std::to_string(runtime.hotkeys().size()));
    if (registered != Status::Ok) {
        finish(runtime);
        return registered == Status::Conflict ? 3 : 4;
    }

    {
        const HoldQuit watchdog(runtime, hold_ms);
        runtime.run();
    }
    emit("SUMMARY", "hits=" + std::to_string(hits.load()) + " hold_ms=" + std::to_string(hold_ms));
    return 0;
}

// ---------------- autostart ----------------

int mode_autostart(const Argv& v) {
    const std::string action = opt_value(v, "--action", "get");
    const std::string app_id = opt_value(v, "--app-id", "fns-system-showcase");
    const std::string extra_args = opt_value(v, "--args", "");

    RuntimeConfig config;
    config.window.title = "FNS Autostart Showcase";
    config.window.width = 480;
    config.window.height = 320;
    config.app_id = app_id;
    config.start_url.clear();

    Runtime runtime(config, fns::examples::make_host_platform());
    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }
    emit("SUPPORTED", "autostart=" + std::string(runtime.autostart_supported() ? "1" : "0") +
                          " app_id=\"" + app_id + "\"");

    if (action == "on" || action == "off") {
        const Status set_status = runtime.set_autostart(action == "on", extra_args);
        emit("SET", "action=" + action + " status=" + std::string(status_text(set_status)));
    }
    const std::optional<bool> enabled = runtime.autostart_enabled();
    emit("GET", "enabled=" + std::string(enabled.has_value() ? (*enabled ? "1" : "0") : "-1"));
    finish(runtime);
    return 0;
}

// ---------------- state ----------------

int mode_state(const Argv& v) {
    const std::string file = opt_value(v, "--file", "");
    if (file.empty()) {
        std::fprintf(stderr, "state mode needs --file PATH\n");
        return 64;
    }
    const bool offscreen = has_flag(v, "--offscreen");
    const bool corrupt = has_flag(v, "--corrupt");
    const int hold_ms = opt_int(v, "--hold", 800);

    if (offscreen || corrupt) {
        const std::filesystem::path state_path(file);
        fns::kernel::StateStore store{state_path};
        if (corrupt) {
            store.set("window.0", "{\"x\":1}");  // 字段不全＝parse 拒绝→整体回落
        } else {
            WindowState far;
            far.x = 90000;
            far.y = 90000;
            far.width = 640;
            far.height = 420;
            store.set("window.0", fns::kernel::serialize_window_state(far));
        }
        store.save();
        emit("PREWRITE",
             "file=\"" + file + "\" kind=" + (corrupt ? "\"corrupt\"" : "\"offscreen\""));
    }

    RuntimeConfig config;
    config.window.title = "FNS State Showcase";
    config.window.width = 640;
    config.window.height = 420;
    config.app_id = "fns-system-showcase";
    config.window_state_file = std::filesystem::path(file);
    config.restore_on_start = true;
    config.start_url.clear();

    Runtime runtime(config, fns::examples::make_host_platform());
    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }

    auto report_geometry = [&](std::string_view tag) {
        fns::kernel::Window* window = runtime.window_at(0);
        if (window == nullptr) {
            emit(tag, "reason=\"no_window\"");
            return;
        }
        const WindowState state = window->get_state();
        emit(tag, "x=" + std::to_string(state.x) + " y=" + std::to_string(state.y) +
                      " w=" + std::to_string(state.width) + " h=" + std::to_string(state.height) +
                      " max=" + (state.maximized ? "1" : "0"));
    };
    // 装配期 restore 已发生：报恢复后几何（对拍 window.state_restored 日志行）。
    report_geometry("RESTORED_GEOMETRY");

    // --move x y：两枚跟随整数。
    for (std::size_t k = 1; k + 2 < v.size(); ++k) {
        if (v[k] != "--move") {
            continue;
        }
        const int mx = std::atoi(v[k + 1].c_str());
        const int my = std::atoi(v[k + 2].c_str());
        fns::kernel::Window* window = runtime.window_at(0);
        if (window != nullptr) {
            WindowState target = window->get_state();
            target.x = mx;
            target.y = my;
            const auto result = window->apply_state(target);
            emit("MOVE_APPLY", "applied=" + std::string(result.applied ? "1" : "0") +
                                   " clamped=" + std::string(result.clamped ? "1" : "0") +
                                   " to=" + std::to_string(mx) + "," + std::to_string(my));
            report_geometry("GEOMETRY_AFTER_MOVE");
        }
        break;
    }
    if (has_flag(v, "--maximize")) {
        fns::kernel::Window* window = runtime.window_at(0);
        if (window != nullptr) {
            emit("MAXIMIZE", "status=" + std::string(status_text(window->maximize())));
            report_geometry("GEOMETRY_AFTER_MAXIMIZE");
        }
    }

    // 优雅退出：退出快照（persist_window_state_snapshot）在收口路径落盘。
    {
        const HoldQuit watchdog(runtime, hold_ms);
        runtime.run();
    }
    emit("EXITED", "file=\"" + file + "\"");
    return 0;
}

// ---------------- frameless ----------------

int mode_frameless(const Argv& v) {
    const bool opaque = has_flag(v, "--opaque");
    const int hold_ms = opt_int(v, "--hold", 20000);

    RuntimeConfig config;
    config.window.title = "FNS Frameless Showcase";
    config.window.width = 720;
    config.window.height = 480;
    config.window.frameless = true;
    config.window.transparent = !opaque;
    config.app_id = "fns-system-showcase";
    config.start_url.clear();
    config.start_html = showcase_html("FNS frameless + transparent showcase");

    Runtime runtime(config, fns::examples::make_host_platform());
    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }
    fns::kernel::Window* window = runtime.window_at(0);
    if (window != nullptr) {
        std::vector<fns::kernel::Rect> regions;
        regions.push_back(fns::kernel::Rect{0, 0, 720, 40});  // 顶条＝标题拖拽区
        emit("DRAG_REGIONS",
             "status=" + std::string(status_text(window->set_drag_regions(regions))));
        emit("MAXIMIZE", "status=" + std::string(status_text(window->maximize())));
        emit("UNMAXIMIZE", "status=" + std::string(status_text(window->unmaximize())));
        if (has_flag(v, "--drag-probe")) {
            emit("START_DRAG", "status=" + std::string(status_text(window->start_drag())));
        }
    }
    {
        const HoldQuit watchdog(runtime, hold_ms);
        // show() 在 run() 入口发生（runtime.cpp:384-388），故 is_open 探针经 post
        // 排到 UI 线程、run 起来后再读，避免 run 前探测的 open=0 假象。
        runtime.platform().post([&runtime, opaque] {
            fns::kernel::Window* w = runtime.window_at(0);
            emit("WINDOW_SHOWN", "open=" + std::string(w != nullptr && w->is_open() ? "1" : "0") +
                                     " frameless=1 transparent=" + (opaque ? "0" : "1"));
        });
        runtime.run();
    }
    emit("EXITED", "mode=\"frameless\"");
    return 0;
}

// ---------------- focus（#26 残差：多窗焦点回调） ----------------

int mode_focus(const Argv& v) {
    const int rounds = opt_int(v, "--rounds", 3);

    RuntimeConfig config;
    config.window.title = "FNS Focus Showcase W0";
    config.window.width = 640;
    config.window.height = 400;
    config.app_id = "fns-system-showcase";
    config.start_url.clear();

    Runtime runtime(config, fns::examples::make_host_platform());
    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }
    fns::kernel::WindowOptions second;
    second.title = "FNS Focus Showcase W1";
    second.width = 560;
    second.height = 360;
    if (runtime.create_window(second) == nullptr) {
        emit("FAIL", "reason=\"create_window\"");
        return 3;
    }
    for (std::size_t index = 0; index < runtime.window_count(); ++index) {
        fns::kernel::Window* window = runtime.window_at(index);
        if (window == nullptr) {
            continue;
        }
        window->set_focus_handler([index] { emit("FOCUS", "index=" + std::to_string(index)); });
    }

    // focus_window 须 UI 线程（runtime.h:118）＝切换一律经 platform().post 排程；
    // 节拍放驱动线程，不占 UI 线程。
    std::thread driver([&runtime, rounds] {
        for (int round = 0; round < rounds; ++round) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            runtime.platform().post([&runtime] { (void)runtime.focus_window(1); });
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            runtime.platform().post([&runtime] { (void)runtime.focus_window(0); });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        runtime.quit();
    });
    runtime.run();
    driver.join();
    emit("SUMMARY", "rounds=" + std::to_string(rounds));
    return 0;
}

// ---------------- instance（#26 残差：二实例定向） ----------------

int mode_instance(const Argv& v) {
    const std::string id = opt_value(v, "--id", "fns-system-showcase-instance");
    const int hold_ms = opt_int(v, "--hold", 15000);
    std::vector<std::string> forwarded_args;
    for (std::size_t k = 1; k + 1 < v.size(); ++k) {
        if (v[k] == "--arg") {
            forwarded_args.push_back(v[++k]);
        }
    }

    RuntimeConfig config;
    config.window.title = "FNS Instance Showcase";
    config.window.width = 560;
    config.window.height = 360;
    config.app_id = "fns-system-showcase";
    config.single_instance_id = id;
    config.startup_args = forwarded_args;
    config.start_url.clear();

    Runtime runtime(config, fns::examples::make_host_platform());
    const auto state = runtime.claim_instance();
    emit("CLAIM", "state=" + std::to_string(static_cast<int>(state)) + " id=\"" + id + "\"");
    if (state != fns::kernel::InstanceState::Primary) {
        // Secondary＝转发已发生（instance_runtime.cpp claim/forward 路径），直接收工。
        return state == fns::kernel::InstanceState::Secondary ? 0 : 4;
    }

    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }
    runtime.events().subscribe("instance.forwarded", [&runtime](std::string_view payload) {
        emit("FORWARDED", "payload=" + std::string(payload));
        runtime.quit();
    });
    {
        const HoldQuit watchdog(runtime, hold_ms);
        runtime.run();
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const Argv v(argv, argv + argc);
    if (v.size() < 2) {
        std::fprintf(
            stderr,
            "usage: system_showcase <hotkey|autostart|state|frameless|focus|instance> [opts]\n");
        return 64;
    }
    const std::string mode = v[1];
    if (mode == "hotkey") {
        return mode_hotkey(v);
    }
    if (mode == "autostart") {
        return mode_autostart(v);
    }
    if (mode == "state") {
        return mode_state(v);
    }
    if (mode == "frameless") {
        return mode_frameless(v);
    }
    if (mode == "focus") {
        return mode_focus(v);
    }
    if (mode == "instance") {
        return mode_instance(v);
    }
    std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
    return 64;
}
