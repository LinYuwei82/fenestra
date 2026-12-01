#if defined(_WIN32)

#include "plugin_host_transport.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace fns::kernel::detail {
namespace {

// 父进程侧通道：读句柄 + 写句柄 + 子进程句柄。
class Win32Transport final : public HostTransport {
   public:
    Win32Transport(HANDLE read_handle, HANDLE write_handle, HANDLE process, HANDLE job)
        : read_(read_handle), write_(write_handle), process_(process), job_(job) {}

    ~Win32Transport() override {
        close_write();
        if (!wait(1000)) {
            terminate();
            (void)wait(2000);
        }
        close();
        if (process_ != nullptr) {
            CloseHandle(process_);
            process_ = nullptr;
        }
        // KILL_ON_JOB_CLOSE：关闭最后一个 Job 句柄时确保宿主进程不残留。
        if (job_ != nullptr) {
            CloseHandle(job_);
            job_ = nullptr;
        }
    }

    std::ptrdiff_t read(std::span<std::byte> out) override {
        if (read_ == nullptr || out.empty()) {
            return -1;
        }
        const DWORD request = static_cast<DWORD>(std::min<std::size_t>(out.size(), 1u << 20));
        DWORD received = 0;
        if (ReadFile(read_, out.data(), request, &received, nullptr) == FALSE) {
            return -1;
        }
        return static_cast<std::ptrdiff_t>(received);
    }

    bool write_all(std::span<const std::byte> bytes) override {
        if (write_ == nullptr) {
            return false;
        }
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const DWORD chunk =
                static_cast<DWORD>(std::min<std::size_t>(bytes.size() - offset, 1u << 20));
            DWORD written = 0;
            if (WriteFile(write_, bytes.data() + offset, chunk, &written, nullptr) == FALSE ||
                written == 0) {
                return false;
            }
            offset += written;
        }
        return true;
    }

    void close_write() override {
        if (write_ != nullptr) {
            CloseHandle(write_);
            write_ = nullptr;
        }
    }

    void close() override {
        if (read_ != nullptr) {
            CloseHandle(read_);
            read_ = nullptr;
        }
        close_write();
    }

    void terminate() override {
        if (process_ != nullptr) {
            (void)TerminateProcess(process_, 1);
        }
    }

    bool wait(int timeout_ms) override {
        if (process_ == nullptr) {
            return true;
        }
        return WaitForSingleObject(process_, static_cast<DWORD>(timeout_ms)) == WAIT_OBJECT_0;
    }

   private:
    HANDLE read_ = nullptr;
    HANDLE write_ = nullptr;
    HANDLE process_ = nullptr;
    HANDLE job_ = nullptr;
};

// 宿主进程侧：直接读写标准输入输出句柄。
class Win32StdioTransport final : public HostTransport {
   public:
    std::ptrdiff_t read(std::span<std::byte> out) override {
        HANDLE handle = GetStdHandle(STD_INPUT_HANDLE);
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE || out.empty()) {
            return -1;
        }
        const DWORD request = static_cast<DWORD>(std::min<std::size_t>(out.size(), 1u << 20));
        DWORD received = 0;
        if (ReadFile(handle, out.data(), request, &received, nullptr) == FALSE) {
            return -1;
        }
        return static_cast<std::ptrdiff_t>(received);
    }

    bool write_all(std::span<const std::byte> bytes) override {
        HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
            return false;
        }
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const DWORD chunk =
                static_cast<DWORD>(std::min<std::size_t>(bytes.size() - offset, 1u << 20));
            DWORD written = 0;
            if (WriteFile(handle, bytes.data() + offset, chunk, &written, nullptr) == FALSE ||
                written == 0) {
                return false;
            }
            offset += written;
        }
        return true;
    }

    void close_write() override {}
    void close() override {}
    void terminate() override { ExitProcess(1); }
    bool wait(int) override { return true; }
};

}  // namespace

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

// 资源上限通过 Job Object 由父进程强制：内存、用户态 CPU 时间与随父关闭而终止。
HANDLE create_limits_job(const HostProcessArgs& args, std::string& error) {
    const bool needs_limits = args.max_memory_mb > 0 || args.max_cpu_seconds > 0;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr) {
        if (needs_limits) {
            error = "CreateJobObject failed (" + std::to_string(GetLastError()) + ")";
        }
        return nullptr;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (args.max_memory_mb > 0) {
        limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        limits.ProcessMemoryLimit = static_cast<SIZE_T>(args.max_memory_mb) * 1024u * 1024u;
    }
    if (args.max_cpu_seconds > 0) {
        limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PROCESS_TIME;
        limits.BasicLimitInformation.PerProcessUserTimeLimit.QuadPart =
            static_cast<LONGLONG>(args.max_cpu_seconds) * 10'000'000LL;
    }
    if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ==
        FALSE) {
        if (needs_limits) {
            error = "SetInformationJobObject failed (" + std::to_string(GetLastError()) + ")";
            CloseHandle(job);
            return nullptr;
        }
    }
    return job;
}

std::unique_ptr<HostTransport> spawn_host_process(const HostProcessArgs& args, std::string& error) {
    const std::filesystem::path& executable = args.executable;
    std::string job_error;
    HANDLE job = create_limits_job(args, job_error);
    if (job == nullptr && !job_error.empty()) {
        error = std::move(job_error);
        return nullptr;
    }

    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE child_stdin = nullptr;   // 子进程读端
    HANDLE parent_write = nullptr;  // 父进程写端
    HANDLE parent_read = nullptr;   // 父进程读端
    HANDLE child_stdout = nullptr;  // 子进程写端
    HANDLE null_output = INVALID_HANDLE_VALUE;

    auto cleanup_job = [&job] {
        if (job != nullptr) {
            CloseHandle(job);
            job = nullptr;
        }
    };

    if (CreatePipe(&child_stdin, &parent_write, &security, 0) == FALSE) {
        error = "CreatePipe failed (" + std::to_string(GetLastError()) + ")";
        cleanup_job();
        return nullptr;
    }
    if (CreatePipe(&parent_read, &child_stdout, &security, 0) == FALSE) {
        error = "CreatePipe failed (" + std::to_string(GetLastError()) + ")";
        CloseHandle(child_stdin);
        CloseHandle(parent_write);
        cleanup_job();
        return nullptr;
    }
    // 父端不能被后续子进程继承，否则管道关闭语义会被破坏。
    (void)SetHandleInformation(parent_write, HANDLE_FLAG_INHERIT, 0);
    (void)SetHandleInformation(parent_read, HANDLE_FLAG_INHERIT, 0);
    null_output = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = child_stdin;
    startup.hStdOutput = child_stdout;
    startup.hStdError = null_output == INVALID_HANDLE_VALUE ? nullptr : null_output;

    std::wstring command_line = quote_argument(executable.wstring()) + L" --fns-plugin-host";
    if (args.heartbeat_ms > 0) {
        command_line += L" --heartbeat-ms=" + std::to_wstring(args.heartbeat_ms);
    }
    if (args.max_memory_mb > 0) {
        command_line += L" --memory-mb=" + std::to_wstring(args.max_memory_mb);
    }
    if (args.max_cpu_seconds > 0) {
        command_line += L" --cpu-seconds=" + std::to_wstring(args.max_cpu_seconds);
    }
    if (!args.log_path.empty()) {
        command_line += L" --log=" + quote_argument(args.log_path.wstring());
    }

    PROCESS_INFORMATION process{};
    // 挂起创建，先加入 Job 再放行，避免启动初期绕过资源上限。
    const DWORD flags = CREATE_NO_WINDOW | (job != nullptr ? CREATE_SUSPENDED : 0u);
    const BOOL created = CreateProcessW(executable.wstring().c_str(), command_line.data(), nullptr,
                                        nullptr, TRUE, flags, nullptr, nullptr, &startup, &process);

    CloseHandle(child_stdin);
    CloseHandle(child_stdout);
    if (null_output != INVALID_HANDLE_VALUE) {
        CloseHandle(null_output);
    }

    if (created == FALSE) {
        error = "CreateProcess failed (" + std::to_string(GetLastError()) + ")";
        CloseHandle(parent_write);
        CloseHandle(parent_read);
        cleanup_job();
        return nullptr;
    }
    if (job != nullptr) {
        if (AssignProcessToJobObject(job, process.hProcess) == FALSE) {
            error = "AssignProcessToJobObject failed (" + std::to_string(GetLastError()) + ")";
            (void)TerminateProcess(process.hProcess, 1);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            CloseHandle(parent_write);
            CloseHandle(parent_read);
            cleanup_job();
            return nullptr;
        }
        (void)ResumeThread(process.hThread);
    }
    CloseHandle(process.hThread);
    return std::make_unique<Win32Transport>(parent_read, parent_write, process.hProcess, job);
}

std::unique_ptr<HostTransport> make_stdio_transport() {
    return std::make_unique<Win32StdioTransport>();
}

}  // namespace fns::kernel::detail

#endif  // _WIN32
