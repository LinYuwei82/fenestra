#include "fns/kernel/crash.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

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

#if !defined(_WIN32) && defined(__has_include)
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define FNS_HAS_BACKTRACE 1
#endif
#endif

namespace fns::kernel {
namespace {

// 崩溃处理器内不能安全使用堆分配，运行环境与最近命令用定长缓冲保存。
constexpr std::size_t kMaxId = 96;
constexpr std::size_t kMaxDir = 512;
constexpr std::size_t kMaxVersion = 64;
constexpr std::size_t kMaxPlatform = 96;
constexpr std::size_t kMaxWindow = 192;
constexpr std::size_t kMaxCommand = 64;
constexpr std::size_t kMaxRecentCommands = 16;
constexpr std::size_t kMaxFrames = 24;
constexpr std::size_t kStackCapacity = 640;
constexpr std::size_t kReportCapacity = 4096;

char g_app_id[kMaxId] = {};
char g_dump_dir[kMaxDir] = {};
char g_version[kMaxVersion] = {};
char g_platform[kMaxPlatform] = {};
char g_window[kMaxWindow] = {};
bool g_installed = false;
// 最近命令环：写入方先清长度、再写内容、最后发布长度，读取方只读已发布内容。
struct CommandSlot {
    char name[kMaxCommand] = {};
    std::atomic<unsigned> length{0};
};

CommandSlot g_recent[kMaxRecentCommands];
std::atomic<unsigned long long> g_recent_total{0};

void copy_bounded(char* destination, std::size_t capacity, std::string_view text) noexcept {
    const std::size_t length = text.size() < capacity - 1 ? text.size() : capacity - 1;
    std::memcpy(destination, text.data(), length);
    destination[length] = '\0';
}
// 命令名会写入单行 JSON，记录时即剔除控制字符与引号，信号路径可直接原样输出。
char json_safe_char(char c) noexcept {
    const auto code = static_cast<unsigned char>(c);
    if (code < 0x20 || c == '"' || c == '\\') {
        return '_';
    }
    return c;
}
long long current_time() noexcept { return static_cast<long long>(std::time(nullptr)); }
void append_hex(char* buffer, std::size_t& length, std::size_t capacity,
                unsigned long long value) noexcept {
    char digits[16];
    std::size_t count = 0;
    do {
        const unsigned nibble = static_cast<unsigned>(value & 0xFULL);
        digits[count++] = static_cast<char>(nibble < 10 ? '0' + nibble : 'a' + nibble - 10);
        value >>= 4;
    } while (value != 0 && count < sizeof(digits));
    if (length + 2 < capacity) {
        buffer[length++] = '0';
        buffer[length++] = 'x';
    }
    while (count > 0 && length < capacity - 1) {
        buffer[length++] = digits[--count];
    }
    buffer[length] = '\0';
}
void append_addresses(char* buffer, std::size_t& length, std::size_t capacity,
                      const void* const* frames, int count) noexcept {
    for (int i = 0; i < count && length + 20 < capacity; ++i) {
        if (i != 0) {
            buffer[length++] = ' ';
        }
        append_hex(buffer, length, capacity,
                   static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(frames[i])));
    }
}
// 尽力采集调用栈：Windows 用 CaptureStackBackTrace，POSIX 用 backtrace。
// 两者都不保证在信号处理器内完全安全，但足以在致命退出前留下帧地址。
void capture_stack(char* buffer, std::size_t capacity) noexcept {
    if (capacity == 0) {
        return;
    }
    buffer[0] = '\0';
    std::size_t length = 0;
#if defined(_WIN32)
    void* frames[kMaxFrames] = {};
    const USHORT count = CaptureStackBackTrace(1, kMaxFrames, frames, nullptr);
    append_addresses(buffer, length, capacity, frames, static_cast<int>(count));
#elif defined(FNS_HAS_BACKTRACE)
    void* frames[kMaxFrames] = {};
    const int count = ::backtrace(frames, static_cast<int>(kMaxFrames));
    append_addresses(buffer, length, capacity, frames, count > 0 ? count : 0);
#else
    (void)length;
#endif
}
void snapshot_recent_commands(std::vector<std::string>& out) {
    const unsigned long long total = g_recent_total.load(std::memory_order_acquire);
    const std::size_t count =
        total < kMaxRecentCommands ? static_cast<std::size_t>(total) : kMaxRecentCommands;
    out.clear();
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const unsigned long long index = total - count + i;
        const CommandSlot& slot = g_recent[index % kMaxRecentCommands];
        const unsigned length = slot.length.load(std::memory_order_acquire);
        out.emplace_back(slot.name, length);
    }
}
// 崩溃文件一律追加写入；同一进程若多次进入处理器，记录不会互相覆盖。
std::filesystem::path crash_path(const char* suffix) {
    if (g_dump_dir[0] == '\0') {
        return {};
    }
#if defined(_WIN32)
    const long long process_id = static_cast<long long>(GetCurrentProcessId());
#else
    const long long process_id = static_cast<long long>(::getpid());
#endif
    const std::string name =
        std::string("crash-") + g_app_id + "-" + std::to_string(process_id) + suffix;
    return std::filesystem::path(g_dump_dir) / name;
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
    std::ofstream out(crash_path(".json"), std::ios::binary | std::ios::app);
    if (out) {
        out << json << '\n';
    }
}
void fill_context(CrashReport& report) {
    report.app_id = g_app_id;
    report.app_version = g_version;
    report.platform = g_platform;
    report.window = g_window;
    report.timestamp = current_time();
}
void on_terminate() {
    CrashReport report;
    fill_context(report);
    report.detail = "std::terminate";
    char stack[kStackCapacity];
    capture_stack(stack, sizeof(stack));
    report.stack = stack;
    snapshot_recent_commands(report.recent_commands);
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
    HANDLE file = CreateFileW(crash_path(".dmp").wstring().c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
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
    fill_context(report);
    report.code = record != nullptr ? static_cast<long long>(record->ExceptionCode) : 0;
    report.address =
        record != nullptr ? reinterpret_cast<unsigned long long>(record->ExceptionAddress) : 0;
    report.detail = "unhandled exception";
    char stack[kStackCapacity];
    capture_stack(stack, sizeof(stack));
    report.stack = stack;
    snapshot_recent_commands(report.recent_commands);
    write_report(report);
    write_minidump(info);
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
void append_text(char* buffer, std::size_t& length, std::size_t capacity,
                 std::string_view text) noexcept {
    for (const char c : text) {
        if (length >= capacity - 1) {
            return;
        }
        buffer[length++] = c;
    }
    buffer[length] = '\0';
}

void append_uint(char* buffer, std::size_t& length, std::size_t capacity,
                 unsigned long long value) noexcept {
    char digits[24];
    std::size_t count = 0;
    do {
        digits[count++] = static_cast<char>('0' + (value % 10));
        value /= 10;
    } while (value != 0 && count < sizeof(digits));
    while (count > 0 && length < capacity - 1) {
        buffer[length++] = digits[--count];
    }
    buffer[length] = '\0';
}

// 在信号处理器内拼出 crash 文件路径，避免任何堆分配。
// 文件名与 crash_path() 一致带 PID：read_last_crash 按 crash-<app>-<pid> 前缀查找。
bool build_crash_path(char* buffer, std::size_t capacity, std::size_t& length) noexcept {
    if (g_dump_dir[0] == '\0') {
        return false;
    }
    for (std::size_t i = 0; g_dump_dir[i] != '\0' && length < capacity - 1; ++i) {
        buffer[length++] = g_dump_dir[i];
    }
    append_text(buffer, length, capacity, "/crash-");
    for (std::size_t i = 0; g_app_id[i] != '\0' && length < capacity - 1; ++i) {
        buffer[length++] = g_app_id[i];
    }
    append_text(buffer, length, capacity, "-");
    append_uint(buffer, length, capacity, static_cast<unsigned long long>(::getpid()));
    append_text(buffer, length, capacity, ".json");
    buffer[length] = '\0';
    return true;
}

// 在信号处理器内拼出完整报告，包括环境、最近命令与堆栈帧地址。
void build_fatal_json(char* buffer, std::size_t capacity, int signal_number) noexcept {
    std::size_t length = 0;
    append_text(buffer, length, capacity, "{\"app\":\"");
    append_text(buffer, length, capacity, g_app_id);
    append_text(buffer, length, capacity, "\",\"version\":\"");
    append_text(buffer, length, capacity, g_version);
    append_text(buffer, length, capacity, "\",\"platform\":\"");
    append_text(buffer, length, capacity, g_platform);
    append_text(buffer, length, capacity, "\",\"window\":\"");
    append_text(buffer, length, capacity, g_window);
    append_text(buffer, length, capacity, "\",\"time\":");
    append_uint(buffer, length, capacity, static_cast<unsigned long long>(current_time()));
    append_text(buffer, length, capacity, ",\"code\":");
    append_uint(buffer, length, capacity, static_cast<unsigned long long>(signal_number));
    append_text(buffer, length, capacity, ",\"address\":0,\"detail\":\"fatal signal\"");

    const unsigned long long total = g_recent_total.load(std::memory_order_acquire);
    const std::size_t count =
        total < kMaxRecentCommands ? static_cast<std::size_t>(total) : kMaxRecentCommands;
    append_text(buffer, length, capacity, ",\"recent_commands\":[");
    for (std::size_t i = 0; i < count; ++i) {
        const unsigned long long index = total - count + i;
        const CommandSlot& slot = g_recent[index % kMaxRecentCommands];
        const unsigned size = slot.length.load(std::memory_order_acquire);
        if (i != 0) {
            append_text(buffer, length, capacity, ",");
        }
        append_text(buffer, length, capacity, "\"");
        append_text(buffer, length, capacity, std::string_view(slot.name, size));
        append_text(buffer, length, capacity, "\"");
    }
    char stack[kStackCapacity];
    capture_stack(stack, sizeof(stack));
    append_text(buffer, length, capacity, "],\"stack\":\"");
    append_text(buffer, length, capacity, stack);
    append_text(buffer, length, capacity, "\"}\n");
}

// 信号处理器只使用 write() 等异步信号安全接口。
void fatal_signal(int signal_number) {
    char buffer[kReportCapacity];
    build_fatal_json(buffer, sizeof(buffer), signal_number);
    const std::size_t length = std::strlen(buffer);

    char path[kMaxDir + kMaxId + 32];
    std::size_t path_length = 0;
    if (build_crash_path(path, sizeof(path), path_length)) {
        const int fd = ::open(path, O_CREAT | O_WRONLY | O_APPEND, 0600);
        if (fd >= 0) {
            // glibc 的 write 带 warn_unused_result，必须接收返回值。
            const ssize_t written = ::write(fd, buffer, length);
            (void)written;
            ::close(fd);
        }
    }
    const ssize_t written = ::write(STDERR_FILENO, buffer, length);
    (void)written;

    ::signal(signal_number, SIG_DFL);
    ::raise(signal_number);
}
#endif

}  // namespace

void set_crash_context(std::string_view app_version, std::string_view platform,
                       std::string_view window) {
    copy_bounded(g_version, sizeof(g_version), app_version);
    copy_bounded(g_platform, sizeof(g_platform), platform);
    copy_bounded(g_window, sizeof(g_window), window);
}

void set_crash_window(std::string_view window) { copy_bounded(g_window, sizeof(g_window), window); }

void record_recent_command(std::string_view command_name) {
    const unsigned long long total = g_recent_total.load(std::memory_order_relaxed);
    CommandSlot& slot = g_recent[total % kMaxRecentCommands];
    slot.length.store(0, std::memory_order_relaxed);
    const std::size_t length =
        command_name.size() < kMaxCommand - 1 ? command_name.size() : kMaxCommand - 1;
    for (std::size_t i = 0; i < length; ++i) {
        slot.name[i] = json_safe_char(command_name[i]);
    }
    slot.name[length] = '\0';
    slot.length.store(static_cast<unsigned>(length), std::memory_order_release);
    g_recent_total.fetch_add(1, std::memory_order_release);
}

void clear_recent_commands() {
    for (CommandSlot& slot : g_recent) {
        slot.length.store(0, std::memory_order_relaxed);
    }
    g_recent_total.store(0, std::memory_order_relaxed);
}

std::string format_crash_report(const CrashReport& report) {
    std::string out;
    out.reserve(256 + report.detail.size() + report.stack.size());
    out += "{\"app\":\"";
    out += json_escape(report.app_id);
    out += "\",\"version\":\"";
    out += json_escape(report.app_version);
    out += "\",\"platform\":\"";
    out += json_escape(report.platform);
    out += "\",\"window\":\"";
    out += json_escape(report.window);
    out += "\",\"time\":";
    out += std::to_string(report.timestamp);
    out += ",\"code\":";
    out += std::to_string(report.code);
    out += ",\"address\":";
    out += std::to_string(report.address);
    out += ",\"detail\":\"";
    out += json_escape(report.detail);
    out += "\",\"recent_commands\":[";
    for (std::size_t i = 0; i < report.recent_commands.size(); ++i) {
        if (i != 0) {
            out += ',';
        }
        out += '"';
        out += json_escape(report.recent_commands[i]);
        out += '"';
    }
    out += "],\"stack\":\"";
    out += json_escape(report.stack);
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
    g_version[0] = '\0';
    g_platform[0] = '\0';
    g_window[0] = '\0';
    g_installed = false;
}

std::optional<CrashRecord> read_last_crash(const std::filesystem::path& dump_dir,
                                           std::string_view app_id) {
    if (dump_dir.empty()) {
        return std::nullopt;
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(dump_dir, ec)) {
        return std::nullopt;
    }
    const std::string prefix = app_id.empty() ? "crash-" : "crash-" + std::string(app_id) + "-";
    std::filesystem::path newest_path;
    std::filesystem::file_time_type newest_time{};
    bool found = false;
    for (const auto& entry : std::filesystem::directory_iterator(dump_dir, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const std::string name = entry.path().filename().string();
        if (!name.starts_with(prefix) || !name.ends_with(".json")) {
            continue;
        }
        const auto stamp = entry.last_write_time(ec);
        if (ec) {
            continue;
        }
        if (!found || stamp > newest_time) {
            newest_time = stamp;
            newest_path = entry.path();
            found = true;
        }
    }
    if (!found) {
        return std::nullopt;
    }
    std::ifstream in(newest_path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return CrashRecord{newest_path, std::move(json)};
}

}  // namespace fns::kernel
