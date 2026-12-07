// Phase A 真机验证载体（不入库，归档到 docs/evidence 附源码）：
// 把收到的外部事件按 JSONL 写入 --result，供驱动脚本断言"恰一次/定向/归一化"。
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#define EE_GETPID _getpid
#else
#include <unistd.h>
#define EE_GETPID getpid
#endif

#include "fns/frontend/ipc_client.h"
#include "fns/kernel/external_event.h"
#include "fns/kernel/file_association.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace {

using fns::kernel::ExternalEvent;
using fns::kernel::InstanceState;
using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;

std::FILE* g_out = nullptr;

std::string json_escape(std::string_view text) {
    std::string out;
    for (char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(c);
                }
        }
    }
    return out;
}

void record(std::string_view topic, std::string_view payload) {
    const long long ms = static_cast<long long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
    if (g_out) {
        std::fprintf(g_out, "{\"t\":%lld,\"pid\":%d,\"topic\":\"%s\",\"payload\":\"%s\"}\n", ms,
                     EE_GETPID(), std::string(topic).c_str(), json_escape(payload).c_str());
        std::fflush(g_out);
    }
    std::printf("ee_harness[%d] %s %.*s\n", EE_GETPID(), std::string(topic).c_str(),
                static_cast<int>(payload.size()), payload.data());
    std::fflush(stdout);
}

void artifact(std::string_view name, std::string_view value) {
    record("artifact." + std::string(name), value);
}

struct Options {
    std::string result;
    std::string instance = "ee.fenestra.phase-a";
    std::string scheme = "fenestra-ee";
    std::string exe;
    std::vector<std::string> openable;
    bool extensions_from_registry = false;
    bool apply_association = false;
    bool unregister_association = false;
    bool file_open_events = true;
    bool take_pending = false;
    int quit_after_events = 0;
    long lifetime_ms = 8000;
};

std::vector<std::string> split_csv(std::string_view text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t comma = text.find_first_of(',', start);
        std::string_view item =
            comma == std::string_view::npos ? text.substr(start) : text.substr(start, comma - start);
        if (!item.empty()) {
            out.emplace_back(item);
        }
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return out;
}

fns::kernel::FileAssociation association_for(const std::string& exe) {
    fns::kernel::FileAssociation association;
    association.extension = ".fnsa";
    association.prog_id = "Fenestra.PhaseAHarness";
    association.description = "Fenestra Phase A harness document";
    association.command = "\"" + exe + "\" \"%1\"";
    return association;
}

const char* instance_state_name(InstanceState state) {
    switch (state) {
        case InstanceState::Disabled: return "disabled";
        case InstanceState::Primary: return "primary";
        case InstanceState::Secondary: return "secondary";
        case InstanceState::Failed: return "failed";
    }
    return "unknown";
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    bool config_activate = true;
    std::vector<std::string> forward_args;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        auto next = [&]() {
            if (i + 1 < argc) {
                return std::string(argv[++i]);
            }
            return std::string();
        };
        if (arg == "--result") {
            options.result = next();
        } else if (arg == "--instance") {
            options.instance = next();
        } else if (arg == "--scheme") {
            options.scheme = next();
        } else if (arg == "--exe") {
            options.exe = next();
        } else if (arg == "--openable") {
            options.openable = split_csv(next());
        } else if (arg == "--extensions-from-registry") {
            options.extensions_from_registry = true;
        } else if (arg == "--apply-association") {
            options.apply_association = true;
        } else if (arg == "--unregister-association") {
            options.unregister_association = true;
        } else if (arg == "--no-file-open-events") {
            options.file_open_events = false;
        } else if (arg == "--take-pending") {
            options.take_pending = true;
        } else if (arg == "--no-activate") {
            config_activate = false;
        } else if (arg == "--quit-after-events") {
            options.quit_after_events = std::atoi(next().c_str());
        } else if (arg == "--lifetime") {
            options.lifetime_ms = std::atol(next().c_str());
        } else {
            forward_args.emplace_back(arg);
        }
    }
    if (options.result.empty()) {
        if (const char* env = std::getenv("FNS_EE_RESULT")) {
            options.result = env;
        } else {
            // LaunchServices 拉起（open -a / open url）不传参数与环境：固定兜底路径。
            options.result = "/tmp/ee-mac/auto.jsonl";
        }
    }
    if (!options.result.empty()) {
        g_out = std::fopen(options.result.c_str(), "a");
    }
    if (options.exe.empty() && argc > 0) {
        options.exe = argv[0];
    }

    // 注销模式：只做系统状态还原，不起窗口。
    if (options.unregister_association) {
        const auto removed =
            fns::kernel::unregister_file_association(association_for(options.exe), false);
        if (removed) {
            artifact("unregister", removed->applied ? "applied" : "planned");
        } else {
            artifact("unregister_error", std::to_string(static_cast<int>(removed.error())));
        }
        return 0;
    }

    // 扩展名双源：注册表派生源（进程内登记）或显式配置回退。
    if (options.extensions_from_registry) {
        const bool dry = !options.apply_association;
        const auto registered = fns::kernel::register_file_association(association_for(options.exe),
                                                                       dry);
        if (registered) {
            artifact("association", registered->applied ? "applied" : "planned");
        } else {
            artifact("association_error", std::to_string(static_cast<int>(registered.error())));
        }
    }

    RuntimeConfig config;
    config.window.title = "Fenestra EE Harness";
    config.window.width = 640;
    config.window.height = 480;
    config.start_html = std::string("<!doctype html><html><body>ee_harness<script>") +
                        std::string(fns::frontend::kIpcClientJs) +
                        "setTimeout(function(){window.__fns.invoke('ee.quit','{}');}," +
                        std::to_string(options.lifetime_ms) + ");</script></body></html>";
    config.single_instance_id = options.instance;
    config.deep_link_scheme = options.scheme;
    config.startup_args = forward_args;
    config.openable_extensions = options.openable;
    config.activate_on_forward = config_activate;

    std::unique_ptr<fns::kernel::Platform> platform;
#if defined(_WIN32)
    platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
    platform = fns::kernel::make_cocoa_platform();
#else
    platform = fns::kernel::make_x11_platform();
#endif

    Runtime runtime(config, std::move(platform));

    // 页面超时后经主线程命令退出（与 ipc_smoke 同款安全模式；
    // 事件回调内直接 quit() 会触发 AppKit run 期断言，属载体禁忌，非管线问题）。
    (void)runtime.commands().add(fns::kernel::CommandDescriptor{
        .name = "ee.quit",
        .capability = "",
        .exec_on = fns::kernel::ExecOn::Main,
        .timeout_ms = 60000,
        .one_way = false,
        .handler = [&runtime](std::string_view) -> fns::kernel::Result<std::string> {
            artifact("quit", "page-timeout");
            runtime.quit();
            return std::string("ok");
        }});

    std::atomic<int> seen{0};
    auto note = [&seen, quit_after = options.quit_after_events](
                    std::string_view topic, std::string_view payload) {
        record(topic, payload);
        if (quit_after > 0) {
            ++seen;
        }
    };
    (void)runtime.events().subscribe("deep_link.opened",
                                     [&](std::string_view p) { note("deep_link.opened", p); });
    (void)runtime.events().subscribe("file.opened",
                                     [&](std::string_view p) { note("file.opened", p); });
    (void)runtime.events().subscribe("instance.forwarded",
                                     [&](std::string_view p) { note("instance.forwarded", p); });

    const std::string deep_link_status = [&]() {
        const auto status = runtime.enable_deep_link_events();
        return status == fns::kernel::Status::Ok ? "ok" : "not_supported_or_failed";
    }();
    artifact("deep_link_events", deep_link_status);
    if (options.file_open_events) {
        const auto status = runtime.enable_file_open_events();
        artifact("file_open_events",
                 status == fns::kernel::Status::Ok ? "ok" : "not_supported_or_failed");
    }

    const bool initialized = runtime.initialize();
    artifact("instance_state", instance_state_name(runtime.instance_state()));
    if (runtime.instance_state() == InstanceState::Secondary) {
        // 二次实例：startup_args 已转发，立即退出（不双开的进程侧判据）。
        // 注意框架契约：Secondary 时 initialize() 返回 false，不代表失败。
        return 0;
    }
    if (!initialized) {
        artifact("initialize", "failed");
        return 2;
    }

    if (options.take_pending) {
        for (const ExternalEvent& event : runtime.take_pending_external_events()) {
            std::string joined;
            for (const std::string& item : event.payload) {
                if (!joined.empty()) {
                    joined += " | ";
                }
                joined += item;
            }
            record(std::string("pending.") + fns::kernel::external_event_kind_name(event.kind),
                   joined);
        }
    }

    runtime.run();
    if (g_out) {
        std::fclose(g_out);
    }
    return 0;
}
