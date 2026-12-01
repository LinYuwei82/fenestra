// 崩溃处理：报告 JSON 格式、处理器安装/恢复的幂等性，
// 以及在独立子进程内真实崩溃后落盘、重启时可被读回的完整链路。
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "fns/kernel/crash.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#include <csignal>
#endif

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// 子进程：安装处理器后触发真实致命错误，父进程随后读取崩溃文件。
[[noreturn]] void run_crash_child(const std::filesystem::path& dir) {
    using fns::kernel::install_crash_handler;
    using fns::kernel::record_recent_command;
    using fns::kernel::set_crash_context;

    if (!install_crash_handler("crash-e2e", dir)) {
        std::fprintf(stderr, "child: install failed\n");
        std::_Exit(2);
    }
    set_crash_context("9.9.9", "test/null", "Main Window");
    record_recent_command("demo.first");
    record_recent_command("demo\"second");
#if defined(_WIN32)
    // 抑制错误对话框，避免无人值守测试挂起。
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    RaiseException(0xC0000005u, EXCEPTION_NONCONTINUABLE, 0, nullptr);
#else
    ::raise(SIGSEGV);
#endif
    std::_Exit(3);
}

// 启动崩溃子进程并等待其退出；返回退出码（POSIX 下为 wait status）。
int spawn_crash_child(const std::filesystem::path& exe, const std::filesystem::path& dir) {
#if defined(_WIN32)
    std::wstring command = L"\"" + exe.wstring() + L"\" --crash-child \"" + dir.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                       &startup, &process) == FALSE) {
        return -1;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 0;
    (void)GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
#else
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::execl(exe.c_str(), exe.c_str(), "--crash-child", dir.c_str(),
                static_cast<char*>(nullptr));
        std::_Exit(127);
    }
    if (pid < 0) {
        return -1;
    }
    int status = 0;
    (void)::waitpid(pid, &status, 0);
    return status;
#endif
}

int run_child_checks(const std::filesystem::path& dir) {
    using fns::kernel::read_last_crash;

    const auto record = read_last_crash(dir, "crash-e2e");
    CHECK(record.has_value());
    if (!record.has_value()) {
        return 0;
    }
    const std::string& json = record->json;
    CHECK(json.find("\"app\":\"crash-e2e\"") != std::string::npos);
    CHECK(json.find("\"version\":\"9.9.9\"") != std::string::npos);
    CHECK(json.find("\"platform\":\"test/null\"") != std::string::npos);
    CHECK(json.find("\"window\":\"Main Window\"") != std::string::npos);
    CHECK(json.find("\"time\":") != std::string::npos);
    CHECK(json.find("\"recent_commands\":[\"demo.first\",\"demo_second\"]") != std::string::npos);
    CHECK(json.find("\"stack\":\"") != std::string::npos);
#if defined(_WIN32)
    CHECK(json.find("\"stack\":\"0x") != std::string::npos);
    CHECK(json.find("\"detail\":\"unhandled exception\"") != std::string::npos);
#else
    CHECK(json.find("\"detail\":\"fatal signal\"") != std::string::npos);
#endif
    // 按应用标识过滤：其他应用读不到本条记录；空标识匹配全部。
    CHECK(!read_last_crash(dir, "other-app").has_value());
    CHECK(read_last_crash(dir, {}).has_value());
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    using fns::kernel::CrashReport;
    using fns::kernel::format_crash_report;
    using fns::kernel::install_crash_handler;
    using fns::kernel::read_last_crash;
    using fns::kernel::uninstall_crash_handler;

    // 子进程模式：真实崩溃会终止进程，不会返回。
    if (argc == 3 && std::string(argv[1]) == "--crash-child") {
        run_crash_child(std::filesystem::path(argv[2]));
    }

    CrashReport report;
    report.app_id = "demo\"app";
    report.app_version = "1.2.3";
    report.platform = "win32/webview2";
    report.window = "Demo";
    report.timestamp = 1700000000;
    report.code = 3221225477LL;
    report.address = 0x1234;
    report.detail = "boom\nline";
    report.stack = "0xdead 0xbeef";
    report.recent_commands = {"a.b", "c\"d"};
    const std::string json = format_crash_report(report);
    CHECK(json.find("\"app\":\"demo\\\"app\"") != std::string::npos);
    CHECK(json.find("\"version\":\"1.2.3\"") != std::string::npos);
    CHECK(json.find("\"platform\":\"win32/webview2\"") != std::string::npos);
    CHECK(json.find("\"window\":\"Demo\"") != std::string::npos);
    CHECK(json.find("\"time\":1700000000") != std::string::npos);
    CHECK(json.find("\"code\":3221225477") != std::string::npos);
    CHECK(json.find("\"address\":4660") != std::string::npos);
    CHECK(json.find("\"detail\":\"boom\\nline\"") != std::string::npos);
    CHECK(json.find("\"recent_commands\":[\"a.b\",\"c\\\"d\"]") != std::string::npos);
    CHECK(json.find("\"stack\":\"0xdead 0xbeef\"") != std::string::npos);
    CHECK(json.rfind("{\"app\":", 0) == 0);

    // 空应用标识拒绝安装；安装与卸载均幂等。
    CHECK(!install_crash_handler("", {}));
    CHECK(!read_last_crash({}).has_value());
    uninstall_crash_handler();

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir =
        std::filesystem::temp_directory_path() / ("fns-crash-" + std::to_string(stamp));
    CHECK(install_crash_handler("crash-test", dir));
    CHECK(install_crash_handler("crash-test", dir));
    uninstall_crash_handler();
    uninstall_crash_handler();

    // 真实崩溃链路：子进程写盘，父进程读取。
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path exe = std::filesystem::absolute(argv[0]);
    const int status = spawn_crash_child(exe, dir);
    CHECK(status != 0);
    CHECK(run_child_checks(dir) == 1);
    std::filesystem::remove_all(dir, ec);

    std::printf("crash_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
