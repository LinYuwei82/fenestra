// #8 真机验收驱动：系统域模式（hotkey / autostart）。判据行见 common.h::emit。
#include "../platform_factory.h"
#include "common.h"
#include "fns/kernel/hotkey.h"

namespace fns::showcase {

using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::Status;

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

}  // namespace fns::showcase
