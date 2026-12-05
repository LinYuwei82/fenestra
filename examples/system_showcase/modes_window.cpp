// #8 真机验收驱动：窗口域模式（state / frameless）。判据行见 common.h::emit。
#include <filesystem>

#include "../platform_factory.h"
#include "common.h"
#include "fns/kernel/state.h"
#include "fns/kernel/window_state.h"

namespace fns::showcase {

using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::WindowState;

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

}  // namespace fns::showcase
