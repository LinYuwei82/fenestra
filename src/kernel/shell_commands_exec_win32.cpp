// shell 命令 Win32 执行半段（#9）：CreateProcessW + MSVCRT 引号拼接（参数经
// quote_argument 逐条加引号，绝不把用户输入拼进裸命令行，§2 D2）；run_capture
// 超时 TerminateProcess（§2 D4 无孤儿）；spawn 用 DETACHED_PROCESS 脱管。管道
// 排空与 posix 版同法：PeekNamedPipe 轮询 + child_done 有界退出，防后裔持端卡死。
#if defined(_WIN32)

#include "shell_commands_exec.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace fns::kernel::shell_detail {
namespace {

std::mutex g_managed_mutex;
std::unordered_set<unsigned long long> g_managed_pids;

std::wstring utf8_to_wide(const std::string& text) {
    if (text.empty()) {
        return std::wstring();
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

std::string wide_to_utf8(const std::wstring& text) {
    if (text.empty()) {
        return std::string();
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size,
                        nullptr, nullptr);
    return out;
}

// MSVCRT argv 引号规则（plugin host 判例同款）：反斜杠串在 '"' 前加倍、尾串
// 翻倍，整体加引号。
std::wstring quote_argument(const std::wstring& argument) {
    std::wstring quoted;
    quoted.push_back(L'"');
    std::size_t backslashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
            backslashes = 0;
            continue;
        }
        quoted.append(backslashes, L'\\');
        backslashes = 0;
        quoted.push_back(c);
    }
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

bool executable_file(const std::wstring& candidate) {
    const DWORD attr = GetFileAttributesW(candidate.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

// 程序定位：fixed＝path 原样；path＝PATH 逐目录探查（附 .exe 回退）。
std::expected<std::string, CommandError> locate(const ShellProgram& program) {
    if (!program.resolve_from_path) {
        if (program.path.empty() || !executable_file(utf8_to_wide(program.path))) {
            return std::unexpected(
                CommandError{Status::NotFound,
                             "程序 '" + program.path +
                                 "' 不存在或不可执行。修复：核对 Fenestra.toml [[shell.allowed]] "
                                 "该条目的 path。"});
        }
        return program.path;
    }
    wchar_t path_buffer[8192];
    const DWORD got = GetEnvironmentVariableW(
        L"PATH", path_buffer, static_cast<DWORD>(sizeof(path_buffer) / sizeof(wchar_t)));
    const std::wstring path_env = (got == 0 || got >= sizeof(path_buffer) / sizeof(wchar_t))
                                      ? std::wstring()
                                      : std::wstring(path_buffer, got);
    const std::wstring name = utf8_to_wide(program.path);
    std::size_t start = 0;
    while (start <= path_env.size()) {
        const std::size_t sep = path_env.find(L';', start);
        const std::wstring dir =
            path_env.substr(start, sep == std::wstring::npos ? std::wstring::npos : sep - start);
        if (!dir.empty()) {
            std::wstring candidate = dir + L"\\" + name;
            if (executable_file(candidate)) {
                return wide_to_utf8(candidate);
            }
            candidate += L".exe";
            if (executable_file(candidate)) {
                return wide_to_utf8(candidate);
            }
        }
        if (sep == std::wstring::npos) {
            break;
        }
        start = sep + 1;
    }
    return std::unexpected(
        CommandError{Status::NotFound, "命令 '" + program.path +
                                           "' 在 PATH 中不可得。修复：确认程序已安装，"
                                           "或把条目改为绝对路径（resolve = \"fixed\"）。"});
}

std::wstring build_command_line(const std::string& program, const std::vector<std::string>& args) {
    std::wstring line = quote_argument(utf8_to_wide(program));
    for (const std::string& arg : args) {
        line += L' ' + quote_argument(utf8_to_wide(arg));
    }
    return line;
}

// 子进程回收后（child_done）再无数据即退出；后裔进程可能长期持有写端，不能
// 无限等 EOF。
void drain_handle(HANDLE fd, std::size_t cap, std::string& out, bool& truncated,
                  const std::atomic<bool>& child_done) {
    truncated = false;
    char buffer[4096];
    while (true) {
        DWORD available = 0;
        if (PeekNamedPipe(fd, nullptr, 0, nullptr, &available, nullptr) == FALSE) {
            return;  // 已关闭或出错
        }
        if (available == 0) {
            if (child_done.load()) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        DWORD received = 0;
        const DWORD request = static_cast<DWORD>(std::min<std::size_t>(available, sizeof(buffer)));
        if (ReadFile(fd, buffer, request, &received, nullptr) == FALSE || received == 0) {
            return;
        }
        const std::size_t remain = cap > out.size() ? cap - out.size() : 0;
        out.append(buffer, remain >= static_cast<std::size_t>(received)
                               ? static_cast<std::size_t>(received)
                               : remain);
        if (remain < static_cast<std::size_t>(received)) {
            truncated = true;
        }
    }
}

}  // namespace

std::expected<ShellRunOutcome, CommandError> run_capture(const ShellProgram& program,
                                                         const std::vector<std::string>& args,
                                                         std::size_t max_output_bytes,
                                                         int timeout_ms) {
    auto located = locate(program);
    if (!located) {
        return std::unexpected(located.error());
    }
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE child_stdout_w = nullptr;  // 子进程写端
    HANDLE parent_stdout = nullptr;   // 父进程读端
    HANDLE child_stderr_w = nullptr;
    HANDLE parent_stderr = nullptr;
    HANDLE null_in = nullptr;
    if (CreatePipe(&parent_stdout, &child_stdout_w, &security, 0) == FALSE ||
        CreatePipe(&parent_stderr, &child_stderr_w, &security, 0) == FALSE) {
        return std::unexpected(CommandError{
            Status::Failed, "CreatePipe 失败（错误码 " + std::to_string(GetLastError()) + "）。"});
    }
    (void)SetHandleInformation(parent_stdout, HANDLE_FLAG_INHERIT, 0);
    (void)SetHandleInformation(parent_stderr, HANDLE_FLAG_INHERIT, 0);
    null_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = null_in == INVALID_HANDLE_VALUE ? nullptr : null_in;
    startup.hStdOutput = child_stdout_w;
    startup.hStdError = child_stderr_w;

    std::wstring line = build_command_line(*located, args);
    std::vector<wchar_t> mutable_line(line.begin(), line.end());
    mutable_line.push_back(L'\0');

    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(nullptr, mutable_line.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);

    CloseHandle(child_stdout_w);
    CloseHandle(child_stderr_w);
    if (null_in != INVALID_HANDLE_VALUE) {
        CloseHandle(null_in);
    }
    if (created == FALSE) {
        const DWORD code = GetLastError();
        CloseHandle(parent_stdout);
        CloseHandle(parent_stderr);
        return std::unexpected(
            CommandError{Status::Failed, "CreateProcess 失败（错误码 " + std::to_string(code) +
                                             "）。修复：核对 [[shell.allowed]] 条目的 path。"});
    }

    ShellRunOutcome outcome;
    std::atomic<bool> child_done{false};
    std::thread out_reader([&, h = parent_stdout] {
        drain_handle(h, max_output_bytes, outcome.stdout_text, outcome.stdout_truncated,
                     child_done);
    });
    std::thread err_reader([&, h = parent_stderr] {
        drain_handle(h, max_output_bytes, outcome.stderr_text, outcome.stderr_truncated,
                     child_done);
    });
    const DWORD wait = WaitForSingleObject(process.hProcess, static_cast<DWORD>(timeout_ms));
    if (wait == WAIT_TIMEOUT) {
        outcome.timed_out = true;
        (void)TerminateProcess(process.hProcess, 1);
        (void)WaitForSingleObject(process.hProcess, 5000);
    }
    child_done.store(true);
    out_reader.join();
    err_reader.join();
    CloseHandle(parent_stdout);
    CloseHandle(parent_stderr);

    DWORD exit_code = 0;
    if (GetExitCodeProcess(process.hProcess, &exit_code) == FALSE) {
        exit_code = static_cast<DWORD>(-1);
    }
    outcome.exit_code = static_cast<int>(exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return outcome;
}

std::expected<unsigned long long, CommandError> spawn_detached(
    const ShellProgram& program, const std::vector<std::string>& args) {
    auto located = locate(program);
    if (!located) {
        return std::unexpected(located.error());
    }
    // stdio 全挂 NUL（§2 D3：spawn 丢弃输出），DETACHED_PROCESS 脱离控制台。
    // NUL 句柄须可继承，否则 bInheritHandles 下子进程拿不到 STARTF_USESTDHANDLES。
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    HANDLE null_io =
        CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.hStdInput = null_io;
    startup.hStdOutput = null_io;
    startup.hStdError = null_io;

    std::wstring line = build_command_line(*located, args);
    std::vector<wchar_t> mutable_line(line.begin(), line.end());
    mutable_line.push_back(L'\0');

    PROCESS_INFORMATION process{};
    startup.dwFlags = null_io == INVALID_HANDLE_VALUE ? 0u : STARTF_USESTDHANDLES;
    // DETACHED_PROCESS 与 CREATE_NO_WINDOW 互斥（前者已保证不依附任何控制台）。
    const BOOL created = CreateProcessW(nullptr, mutable_line.data(), nullptr, nullptr,
                                        null_io != INVALID_HANDLE_VALUE ? TRUE : FALSE,
                                        DETACHED_PROCESS, nullptr, nullptr, &startup, &process);
    if (null_io != INVALID_HANDLE_VALUE) {
        CloseHandle(null_io);
    }
    if (created == FALSE) {
        const DWORD code = GetLastError();
        return std::unexpected(
            CommandError{Status::Failed, "CreateProcess 失败（错误码 " + std::to_string(code) +
                                             "）。修复：核对 [[shell.allowed]] 条目的 path。"});
    }
    const unsigned long long pid = static_cast<unsigned long long>(process.dwProcessId);
    {
        std::lock_guard<std::mutex> lock(g_managed_mutex);
        g_managed_pids.insert(pid);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return pid;
}

std::expected<std::string, CommandError> kill_managed_pid(unsigned long long pid) {
    bool managed = false;
    {
        std::lock_guard<std::mutex> lock(g_managed_mutex);
        managed = g_managed_pids.erase(pid) > 0;
    }
    if (!managed) {
        return std::string();  // 表外＝not-managed（无副作用）。
    }
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (process == nullptr) {
        return std::string("already-exited");  // 打开失败＝已退出或权限不足。
    }
    DWORD exit_code = 0;
    if (GetExitCodeProcess(process, &exit_code) == TRUE && exit_code != STILL_ACTIVE) {
        CloseHandle(process);
        return std::string("already-exited");
    }
    const BOOL killed = TerminateProcess(process, 1);
    (void)WaitForSingleObject(process, 5000);
    CloseHandle(process);
    if (killed == FALSE) {
        return std::unexpected(CommandError{
            Status::Failed,
            "TerminateProcess 失败（错误码 " + std::to_string(GetLastError()) + "）。"});
    }
    return std::string("killed");
}

std::string app_dir_utf8() {
    wchar_t buffer[4096];
    const DWORD got =
        GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(sizeof(buffer) / sizeof(wchar_t)));
    if (got == 0 || got >= sizeof(buffer) / sizeof(wchar_t)) {
        return std::string();
    }
    const std::wstring exe(buffer, got);
    const std::size_t slash = exe.rfind(L'\\');
    if (slash == std::wstring::npos) {
        return std::string();
    }
    return wide_to_utf8(exe.substr(0, slash));
}

}  // namespace fns::kernel::shell_detail

#endif  // _WIN32
