// 插件宿主进程入口：从标准输入输出读写协议帧，进程内加载插件并执行命令。
// 插件崩溃只会结束本进程，主进程通过通道 EOF 感知并转为错误。

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <process.h>
#include <shellapi.h>

#include <cstdlib>
#else
#include <sys/resource.h>

#include <unistd.h>
#endif

#include "fns/kernel/log.h"
#include "host/plugin_host_server.h"
#include "kernel/plugin_host_transport.h"

namespace {

using fns::kernel::host_detail::PluginHostServer;

std::uint32_t current_pid() {
#if defined(_WIN32)
    return static_cast<std::uint32_t>(_getpid());
#else
    return static_cast<std::uint32_t>(getpid());
#endif
}

// 宿主启动参数：由主进程通过命令行传入，路径按 UTF-8 解释。
struct HostArgs {
    std::filesystem::path log_path;
    int heartbeat_ms = 0;
    int max_memory_mb = 0;
    int max_cpu_seconds = 0;
};

#if defined(_WIN32)
std::string utf8_from_wide(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size,
                        nullptr, nullptr);
    return out;
}
#endif

// Windows 下 argv 会被 CRT 按 ANSI 代码页转换，改用宽字符命令行取回 UTF-8。
std::vector<std::string> collect_arguments(int argc, char** argv) {
#if defined(_WIN32)
    (void)argc;
    (void)argv;
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    if (wide == nullptr) {
        return {};
    }
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        arguments.push_back(utf8_from_wide(wide[i]));
    }
    LocalFree(wide);
    return arguments;
#else
    return {argv, argv + argc};
#endif
}

std::filesystem::path path_from_utf8(std::string_view text) {
#if defined(_WIN32)
    std::u8string utf8(reinterpret_cast<const char8_t*>(text.data()), text.size());
    return std::filesystem::path(utf8);
#else
    return std::filesystem::path(text);
#endif
}

bool parse_non_negative(std::string_view text, int& out) {
    int value = 0;
    const auto [ptr, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || ptr != text.data() + text.size() || value < 0) {
        return false;
    }
    out = value;
    return true;
}

HostArgs parse_host_args(const std::vector<std::string>& arguments) {
    HostArgs args;
    for (std::size_t i = 1; i < arguments.size(); ++i) {
        const std::string_view argument = arguments[i];
        constexpr std::string_view log_prefix = "--log=";
        constexpr std::string_view heartbeat_prefix = "--heartbeat-ms=";
        constexpr std::string_view memory_prefix = "--memory-mb=";
        constexpr std::string_view cpu_prefix = "--cpu-seconds=";
        if (argument.starts_with(log_prefix)) {
            args.log_path = path_from_utf8(argument.substr(log_prefix.size()));
        } else if (argument.starts_with(heartbeat_prefix)) {
            (void)parse_non_negative(argument.substr(heartbeat_prefix.size()), args.heartbeat_ms);
        } else if (argument.starts_with(memory_prefix)) {
            (void)parse_non_negative(argument.substr(memory_prefix.size()), args.max_memory_mb);
        } else if (argument.starts_with(cpu_prefix)) {
            (void)parse_non_negative(argument.substr(cpu_prefix.size()), args.max_cpu_seconds);
        }
    }
    return args;
}

// POSIX 无 Job Object，由宿主对自己设置地址空间与 CPU 时间上限（尽力而为）。
void apply_resource_limits(const HostArgs& args) {
#if !defined(_WIN32)
#if defined(RLIMIT_AS)
    if (args.max_memory_mb > 0) {
        rlimit limit{};
        limit.rlim_cur = limit.rlim_max = static_cast<rlim_t>(args.max_memory_mb) * 1024u * 1024u;
        (void)::setrlimit(RLIMIT_AS, &limit);
    }
#endif
#if defined(RLIMIT_CPU)
    if (args.max_cpu_seconds > 0) {
        rlimit limit{};
        limit.rlim_cur = limit.rlim_max = static_cast<rlim_t>(args.max_cpu_seconds);
        (void)::setrlimit(RLIMIT_CPU, &limit);
    }
#endif
#else
    (void)args;
#endif
}

int serve(const HostArgs& args) {
#if defined(_WIN32)
    // 宿主是无界面进程：崩溃时不弹窗、不进入 WER 交互流程。
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    apply_resource_limits(args);
    if (!args.log_path.empty() && !fns::kernel::install_file_log_sink(args.log_path)) {
        std::fprintf(stderr, "fns_plugin_host: cannot open log %s\n",
                     args.log_path.string().c_str());
    }
    fns::kernel::log_info("plugin host started",
                          "{\"pid\":" + std::to_string(current_pid()) +
                              ",\"memory_mb\":" + std::to_string(args.max_memory_mb) +
                              ",\"cpu_seconds\":" + std::to_string(args.max_cpu_seconds) + "}");

    auto transport = fns::kernel::detail::make_stdio_transport();
    if (!transport) {
        fns::kernel::log_error("plugin host cannot open stdio transport");
        return 1;
    }
    PluginHostServer server(*transport, args.heartbeat_ms);
    const int result = server.run();
    fns::kernel::log_info("plugin host stopped", "{\"pid\":" + std::to_string(current_pid()) + "}");
    return result;
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> arguments = collect_arguments(argc, argv);
    if (arguments.size() < 2 || arguments[1] != "--fns-plugin-host") {
        std::fprintf(stderr, "fns_plugin_host: internal plugin host process\n");
        return 2;
    }
    return serve(parse_host_args(arguments));
}
