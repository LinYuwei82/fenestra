#if defined(_WIN32)

#include "plugin_host_transport.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace fns::kernel::detail {
namespace {

// 父进程侧通道：读句柄 + 写句柄 + 子进程句柄。
class Win32Transport final : public HostTransport {
   public:
    Win32Transport(HANDLE read_handle, HANDLE write_handle, HANDLE process)
        : read_(read_handle), write_(write_handle), process_(process) {}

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

std::unique_ptr<HostTransport> spawn_host_process(const std::filesystem::path& executable,
                                                  std::string& error) {
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE child_stdin = nullptr;   // 子进程读端
    HANDLE parent_write = nullptr;  // 父进程写端
    HANDLE parent_read = nullptr;   // 父进程读端
    HANDLE child_stdout = nullptr;  // 子进程写端
    HANDLE null_output = INVALID_HANDLE_VALUE;

    if (CreatePipe(&child_stdin, &parent_write, &security, 0) == FALSE) {
        error = "CreatePipe failed (" + std::to_string(GetLastError()) + ")";
        return nullptr;
    }
    if (CreatePipe(&parent_read, &child_stdout, &security, 0) == FALSE) {
        error = "CreatePipe failed (" + std::to_string(GetLastError()) + ")";
        CloseHandle(child_stdin);
        CloseHandle(parent_write);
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

    std::wstring command_line = L"\"" + executable.wstring() + L"\" --fns-plugin-host";
    PROCESS_INFORMATION process{};
    const BOOL created =
        CreateProcessW(executable.wstring().c_str(), command_line.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);

    CloseHandle(child_stdin);
    CloseHandle(child_stdout);
    if (null_output != INVALID_HANDLE_VALUE) {
        CloseHandle(null_output);
    }

    if (created == FALSE) {
        error = "CreateProcess failed (" + std::to_string(GetLastError()) + ")";
        CloseHandle(parent_write);
        CloseHandle(parent_read);
        return nullptr;
    }
    CloseHandle(process.hThread);
    return std::make_unique<Win32Transport>(parent_read, parent_write, process.hProcess);
}

std::unique_ptr<HostTransport> make_stdio_transport() {
    return std::make_unique<Win32StdioTransport>();
}

}  // namespace fns::kernel::detail

#endif  // _WIN32
