#include "fns/kernel/crash.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "fns/kernel/log.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <dbghelp.h>
#else
#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>
#include <csignal>
#endif

namespace fns::kernel {
namespace {

// 崩溃处理器内不能安全使用堆分配，应用标识与目录用定长缓冲保存。
constexpr std::size_t kMaxId = 96;
constexpr std::size_t kMaxDir = 512;

char g_app_id[kMaxId] = {};
char g_dump_dir[kMaxDir] = {};
bool g_installed = false;

void copy_bounded(char* destination, std::size_t capacity, std::string_view text) noexcept {
    const std::size_t length = text.size() < capacity - 1 ? text.size() : capacity - 1;
    std::memcpy(destination, text.data(), length);
    destination[length] = '\0';
}

void write_report(const CrashReport& report) {
    const std::string json = format_crash_report(report);
    std::fputs(json.c_str(), stderr);
    std::fputc('\n', stderr);
    std::fflush(stderr);

    if (g_dump_dir[0] == '\0') {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(g_dump_dir, ec);
#if defined(_WIN32)
    const long long process_id = static_cast<long long>(GetCurrentProcessId());
#else
    const long long process_id = static_cast<long long>(::getpid());
#endif
    const std::string name =
        std::string("crash-") + g_app_id + "-" + std::to_string(process_id) + ".json";
    const std::filesystem::path path = std::filesystem::path(g_dump_dir) / name;
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (out) {
        out << json << '\n';
    }
}

void on_terminate() {
    const CrashReport report{std::string(g_app_id), 0, 0, "std::terminate"};
    write_report(report);
    std::abort();
}

#if defined(_WIN32)
// 生成 minidump 便于事后用调试器还原调用栈；失败不影响 JSON 报告。
void write_minidump(EXCEPTION_POINTERS* info) {
    if (info == nullptr || g_dump_dir[0] == '\0') {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(g_dump_dir, ec);
    const std::string name = std::string("crash-") + g_app_id + "-" +
                             std::to_string(static_cast<long long>(GetCurrentProcessId())) + ".dmp";
    const std::filesystem::path path = std::filesystem::path(g_dump_dir) / name;
    HANDLE file = CreateFileW(path.wstring().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION dump_info{};
    dump_info.ThreadId = GetCurrentThreadId();
    dump_info.ExceptionPointers = info;
    dump_info.ClientPointers = FALSE;
    (void)MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal,
                            &dump_info, nullptr, nullptr);
    CloseHandle(file);
}

LONG WINAPI unhandled_filter(EXCEPTION_POINTERS* info) {
    const auto* record = info != nullptr ? info->ExceptionRecord : nullptr;
    CrashReport report;
    report.app_id = g_app_id;
    report.code = record != nullptr ? static_cast<long long>(record->ExceptionCode) : 0;
    report.address =
        record != nullptr ? reinterpret_cast<unsigned long long>(record->ExceptionAddress) : 0;
    report.detail = "unhandled exception";
    write_report(report);
    write_minidump(info);
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
constexpr std::size_t kReportCapacity = 256;

void append_uint(char* buffer, std::size_t& length, unsigned long long value) noexcept {
    char digits[24];
    std::size_t count = 0;
    do {
        digits[count++] = static_cast<char>('0' + (value % 10));
        value /= 10;
    } while (value != 0 && count < sizeof(digits));
    while (count > 0 && length < kReportCapacity - 1) {
        buffer[length++] = digits[--count];
    }
}

void append_text(char* buffer, std::size_t& length, std::string_view text) noexcept {
    for (const char c : text) {
        if (length >= kReportCapacity - 1) {
            return;
        }
        buffer[length++] = c;
    }
}

// 在信号处理器内拼出 crash 文件路径，避免任何堆分配。
bool build_crash_path(char* buffer, std::size_t capacity, std::size_t& length) noexcept {
    if (g_dump_dir[0] == '\0') {
        return false;
    }
    for (std::size_t i = 0; g_dump_dir[i] != '\0' && length < capacity - 1; ++i) {
        buffer[length++] = g_dump_dir[i];
    }
    append_text(buffer, length, "/crash-");
    for (std::size_t i = 0; g_app_id[i] != '\0' && length < capacity - 1; ++i) {
        buffer[length++] = g_app_id[i];
    }
    append_text(buffer, length, ".json");
    buffer[length] = '\0';
    return true;
}

// 信号处理器只使用 write() 等异步信号安全接口。
void fatal_signal(int signal_number) {
    char buffer[kReportCapacity];
    std::size_t length = 0;
    append_text(buffer, length, "{\"app\":\"");
    append_text(buffer, length, g_app_id);
    append_text(buffer, length, "\",\"code\":");
    append_uint(buffer, length, static_cast<unsigned long long>(signal_number));
    append_text(buffer, length, ",\"address\":0,\"detail\":\"fatal signal\"}\n");

    char path[kMaxDir + kMaxId + 32];
    std::size_t path_length = 0;
    if (build_crash_path(path, sizeof(path), path_length)) {
        const int fd = ::open(path, O_CREAT | O_WRONLY | O_APPEND, 0600);
        if (fd >= 0) {
            // glibc 的 write 带 warn_unused_result，必须接收返回值。
            const ssize_t written = ::write(fd, buffer, length);
            (void)written;
            ::close(fd);
            ::signal(signal_number, SIG_DFL);
            ::raise(signal_number);
        }
    }
    const ssize_t written = ::write(STDERR_FILENO, buffer, length);
    (void)written;

    ::signal(signal_number, SIG_DFL);
    ::raise(signal_number);
}
#endif

}  // namespace

std::string format_crash_report(const CrashReport& report) {
    std::string out;
    out.reserve(128 + report.detail.size());
    out += "{\"app\":\"";
    out += json_escape(report.app_id);
    out += "\",\"code\":";
    out += std::to_string(report.code);
    out += ",\"address\":";
    out += std::to_string(report.address);
    out += ",\"detail\":\"";
    out += json_escape(report.detail);
    out += "\"}";
    return out;
}

bool install_crash_handler(std::string_view app_id, const std::filesystem::path& dump_dir) {
    if (app_id.empty()) {
        return false;
    }
    if (g_installed) {
        return true;
    }
    copy_bounded(g_app_id, sizeof(g_app_id), app_id);
    copy_bounded(g_dump_dir, sizeof(g_dump_dir), dump_dir.string());

    std::set_terminate(&on_terminate);
#if defined(_WIN32)
    (void)SetUnhandledExceptionFilter(&unhandled_filter);
#else
    struct sigaction action;
    std::memset(&action, 0, sizeof(action));
    action.sa_handler = &fatal_signal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESETHAND;
    for (const int signal_number : {SIGSEGV, SIGABRT, SIGILL, SIGFPE, SIGBUS}) {
        (void)::sigaction(signal_number, &action, nullptr);
    }
#endif
    g_installed = true;
    return true;
}

void uninstall_crash_handler() {
    if (!g_installed) {
        return;
    }
    // 恢复默认行为：未捕获异常直接终止进程。
    std::set_terminate(std::abort);
#if defined(_WIN32)
    (void)SetUnhandledExceptionFilter(nullptr);
#else
    struct sigaction action;
    std::memset(&action, 0, sizeof(action));
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);
    for (const int signal_number : {SIGSEGV, SIGABRT, SIGILL, SIGFPE, SIGBUS}) {
        (void)::sigaction(signal_number, &action, nullptr);
    }
#endif
    g_app_id[0] = '\0';
    g_dump_dir[0] = '\0';
    g_installed = false;
}

}  // namespace fns::kernel
