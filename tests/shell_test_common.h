// shell 测试共享夹具（#9 WP1）：500 行门槛下把「命令面守卫」与「真进程执行」
// 两个用例文件拆开后共用的桩与工具。被测进程＝测试可执行文件自身
// （--fns-shell-stub 子命令桩），跨平台免外部依赖。
#pragma once

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// CommandLineToArgvW 在 shellapi.h，LEAN_AND_MEAN 不带它。
#include <shellapi.h>
#include <io.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "fns/command_runtime.h"
#include "fns/kernel/log.h"
#include "fns/kernel/shell_commands.h"

namespace shell_test {

inline int g_failures = 0;
inline std::string g_exe;  // 测试可执行文件绝对路径（stub 复用）

}  // namespace shell_test

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++shell_test::g_failures;                                             \
        }                                                                         \
    } while (false)

namespace shell_test {

using fns::kernel::CommandDescriptor;
using fns::kernel::CommandRegistry;
using fns::kernel::ExecOn;
using fns::kernel::json_escape;
using fns::kernel::ShellOptions;
using fns::kernel::ShellProgram;
using fns::kernel::Status;
namespace fs = std::filesystem;

inline std::string executable_path(int argc, char** argv) {
#if defined(_WIN32)
    wchar_t buffer[4096];
    const DWORD got = GetModuleFileNameW(nullptr, buffer, 4096);
    if (got == 0 || got >= 4096) {
        return argc > 0 ? std::string(argv[0]) : std::string();
    }
    const int size =
        WideCharToMultiByte(CP_UTF8, 0, buffer, static_cast<int>(got), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, buffer, static_cast<int>(got), out.data(), size, nullptr,
                        nullptr);
    return out;
#elif defined(__APPLE__)
    char buffer[4096];
    uint32_t size = sizeof(buffer);
    if (_NSGetExecutablePath(buffer, &size) != 0) {
        return argc > 0 ? std::string(argv[0]) : std::string();
    }
    std::error_code ec;
    const fs::path canonical = fs::canonical(buffer, ec);
    return ec ? std::string(buffer) : canonical.string();
#else
    char buffer[4096];
    const ssize_t got = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (got <= 0) {
        return argc > 0 ? std::string(argv[0]) : std::string();
    }
    buffer[got] = '\0';
    return std::string(buffer);
#endif
}

inline bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

inline ShellProgram stub_program(std::vector<std::string> template_ = {
                                     "--fns-shell-stub", "{mode}", "{extra}"}) {
    ShellProgram program;
    program.name = "stub";
    program.path = g_exe;
    program.resolve_from_path = false;
    program.arg_template = std::move(template_);
    return program;
}

// {"program":"stub","args":["--fns-shell-stub",...]} payload（args 首段固定为
// 桩哨兵字面量，其余经 json_escape）。
inline std::string payload(std::initializer_list<std::string_view> args) {
    std::string joined = "\"--fns-shell-stub\"";
    for (std::string_view arg : args) {
        joined += ",\"" + json_escape(std::string(arg)) + "\"";
    }
    return "{\"program\":\"stub\",\"args\":[" + joined + "]}";
}

// 桩参数取用：Windows 下 main argv 是 CRT 按 ANSI 码页转的窄串（中文在 CI en-US
// 码页丢失/GBK 码页变形），产品面走 CreateProcessW 命令行本就无损——桩一律自取
// 宽命令行还原 UTF-8，测的是框架传参而非 CRT 转换。**判例（@5663280 CI 红）**：
// __wargv/__argc 在窄 main 进程不保证可用（GitHub windows runner 实测
// 全桩模式退化为 unknown→exit 9），改用 GetCommandLineW＋CommandLineToArgvW。
#if defined(_WIN32)
inline const std::vector<std::string>& wide_args() {
    static const std::vector<std::string> args = [] {
        std::vector<std::string> out;
        int count = 0;
        LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
        if (wide == nullptr) {
            return out;
        }
        for (int i = 0; i < count; ++i) {
            const int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr,
                                                 nullptr);
            if (size <= 1) {
                out.emplace_back();
                continue;
            }
            std::string text(static_cast<std::size_t>(size - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, text.data(), size, nullptr, nullptr);
            out.push_back(std::move(text));
        }
        LocalFree(wide);
        return out;
    }();
    return args;
}
#endif  // _WIN32

inline std::string stub_arg(int index, char** argv) {
#if defined(_WIN32)
    (void)argv;
    const auto& args = wide_args();
    if (index >= 0 && static_cast<std::size_t>(index) < args.size()) {
        return args[static_cast<std::size_t>(index)];
    }
    return std::string();
#else
    return index >= 0 ? std::string(argv[index]) : std::string();
#endif
}

// 桩（子进程形态）：echo/stderr3/pidsleep/chatter/quick。
inline int run_stub(int argc, char** argv) {
#if defined(_WIN32)
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    const std::string mode = argc > 2 ? stub_arg(2, argv) : std::string();
    const std::string extra = argc > 3 ? stub_arg(3, argv) : std::string();
    if (mode == "echo") {
        std::fwrite(extra.data(), 1, extra.size(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
        return 0;
    }
    if (mode == "stderr3") {
        std::fwrite(extra.data(), 1, extra.size(), stderr);
        std::fflush(stderr);
        return 3;
    }
    if (mode == "pidsleep") {
#if defined(_WIN32)
        std::printf("%lu\n", static_cast<unsigned long>(GetCurrentProcessId()));
#else
        std::printf("%ld\n", static_cast<long>(getpid()));
#endif
        std::fflush(stdout);
#if defined(_WIN32)
        Sleep(60000);
#else
        sleep(60);
#endif
        return 0;
    }
    if (mode == "chatter") {
        const long bytes = std::strtol(extra.c_str(), nullptr, 10);
        std::string block(1024, 'A');
        for (long written = 0; written < bytes; written += 1024) {
            const std::size_t chunk = static_cast<std::size_t>(bytes - written) > block.size()
                                           ? block.size()
                                           : static_cast<std::size_t>(bytes - written);
            std::fwrite(block.data(), 1, chunk, stdout);
        }
        std::fflush(stdout);
        return 0;
    }
    if (mode == "quick") {
        return 0;
    }
    return 9;
}

inline bool process_alive(unsigned long long pid) {
#if defined(_WIN32)
    HANDLE handle =
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return false;
    }
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(handle, &code) == TRUE && code == STILL_ACTIVE;
    CloseHandle(handle);
    return alive;
#else
    if (kill(static_cast<pid_t>(pid), 0) == 0) {
        return true;
    }
    return errno != ESRCH;  // EPERM＝仍存活
#endif
}

// 从 JSON 串的 "key": 之后提取十进制数（pid 回读共用）。
inline unsigned long long json_number_after(std::string_view text, std::string_view key) {
    const std::size_t mark = text.find(key);
    if (mark == std::string::npos) {
        return 0;
    }
    std::string digits;
    for (std::size_t i = mark + key.size();
         i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])); ++i) {
        digits.push_back(text[i]);
    }
    return digits.empty() ? 0 : std::strtoull(digits.c_str(), nullptr, 10);
}

// stub 注册面（两文件共用）：stub 三段模板＋twoparts 两段模板。CommandRegistry
// 禁拷贝，统一就地填充。
inline void fill_stub_registry(CommandRegistry& registry, std::size_t max_output_bytes = 262144) {
    ShellOptions options;
    options.max_output_bytes = max_output_bytes;
    options.programs = {stub_program({"--fns-shell-stub", "{mode}", "{extra}"}),
                        [] {
                            ShellProgram fixed;
                            fixed.name = "twoparts";
                            fixed.path = g_exe;
                            fixed.resolve_from_path = false;
                            fixed.arg_template = {"--fns-shell-stub", "echo"};
                            return fixed;
                        }()};
    (void)fns::kernel::register_shell_commands(registry, options);
}

// 统一 main 前段：桩分支＋exe 路径定位。返回 true＝继续跑用例。
inline bool bootstrap(int argc, char** argv, const char* test_name) {
    if (argc >= 2 && std::string_view(argv[1]) == "--fns-shell-stub") {
        std::exit(run_stub(argc, argv));
    }
    g_exe = executable_path(argc, argv);
    if (g_exe.empty()) {
        std::fprintf(stderr, "%s: 无法定位自身可执行路径\n", test_name);
        return false;
    }
    return true;
}

inline int report(const char* test_name) {
    if (g_failures == 0) {
        std::printf("%s: ALL PASS\n", test_name);
        return 0;
    }
    std::fprintf(stderr, "%s: %d failure(s)\n", test_name, g_failures);
    return 1;
}

}  // namespace shell_test
