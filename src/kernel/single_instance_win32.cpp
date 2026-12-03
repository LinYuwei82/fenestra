#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "single_instance_channel.h"

namespace fns::kernel::detail {
namespace {

std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

bool write_all(HANDLE pipe, std::string_view data) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        DWORD written = 0;
        const DWORD chunk =
            static_cast<DWORD>(std::min<std::size_t>(data.size() - offset, 1u << 16));
        if (WriteFile(pipe, data.data() + offset, chunk, &written, nullptr) == FALSE ||
            written == 0) {
            return false;
        }
        offset += written;
    }
    return true;
}

bool read_all(HANDLE pipe, char* data, std::size_t size) {
    std::size_t offset = 0;
    while (offset < size) {
        DWORD received = 0;
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(size - offset, 1u << 16));
        if (ReadFile(pipe, data + offset, chunk, &received, nullptr) == FALSE || received == 0) {
            return false;
        }
        offset += received;
    }
    return true;
}

bool read_message(HANDLE pipe, std::string& body) {
    char header[4] = {};
    if (!read_all(pipe, header, sizeof(header))) {
        return false;
    }
    std::uint32_t size = 0;
    for (int index = 3; index >= 0; --index) {
        size = (size << 8) | static_cast<unsigned char>(header[index]);
    }
    if (size > kMaxInstancePayload) {
        return false;
    }
    body.assign(size, '\0');
    return size == 0 || read_all(pipe, body.data(), size);
}

// Windows：命名互斥体判重，命名管道接收后续实例转发的命令行。
class Win32InstanceChannel final : public InstanceChannel {
   public:
    explicit Win32InstanceChannel(std::string_view app_id)
        : app_id_(sanitized_instance_id(app_id)) {}

    ~Win32InstanceChannel() override {
        stop_listener();
        if (mutex_ != nullptr) {
            CloseHandle(mutex_);
            mutex_ = nullptr;
        }
    }

    InstanceState acquire() override {
        const std::wstring name = L"Local\\Fenestra." + utf8_to_wide(app_id_);
        HANDLE handle = CreateMutexW(nullptr, FALSE, name.c_str());
        if (handle == nullptr) {
            return InstanceState::Failed;
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(handle);
            return InstanceState::Secondary;
        }
        mutex_ = handle;
        return InstanceState::Primary;
    }

    bool listen(std::function<void(InstanceCommandLine)> handler) override {
        const HANDLE first = create_pipe();
        if (first == INVALID_HANDLE_VALUE) {
            return false;
        }
        handler_ = std::move(handler);
        thread_ = std::jthread([this, first] { listen_loop(first); });
        return true;
    }

    bool forward(const InstanceCommandLine& args) const override {
        std::string message;
        if (!encode_instance_message(args, message)) {
            return false;
        }
        const std::wstring name = pipe_name();
        const int attempts = kInstanceConnectRetryMs / kInstanceRetryIntervalMs;
        for (int attempt = 0; attempt < attempts; ++attempt) {
            const HANDLE pipe =
                CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe != INVALID_HANDLE_VALUE) {
                const bool ok = write_all(pipe, message);
                FlushFileBuffers(pipe);
                CloseHandle(pipe);
                return ok;
            }
            if (GetLastError() == ERROR_PIPE_BUSY) {
                WaitNamedPipeW(name.c_str(), kInstanceRetryIntervalMs);
            } else {
                Sleep(kInstanceRetryIntervalMs);
            }
        }
        return false;
    }

    void release() override {
        stop_listener();
        if (mutex_ != nullptr) {
            CloseHandle(mutex_);
            mutex_ = nullptr;
        }
    }

   private:
    std::wstring pipe_name() const { return L"\\\\.\\pipe\\Fenestra." + utf8_to_wide(app_id_); }

    HANDLE create_pipe() const {
        return CreateNamedPipeW(pipe_name().c_str(), PIPE_ACCESS_DUPLEX,
                                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0,
                                nullptr);
    }

    void listen_loop(HANDLE first) {
        HANDLE pipe = first;
        while (!stopping_.load()) {
            if (pipe == INVALID_HANDLE_VALUE) {
                pipe = create_pipe();
                if (pipe == INVALID_HANDLE_VALUE) {
                    return;
                }
            }
            bool ok = false;
            std::string body;
            if (connect_pipe(pipe)) {
                ok = read_message(pipe, body);
                FlushFileBuffers(pipe);
                DisconnectNamedPipe(pipe);
            }
            CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
            if (ok && handler_) {
                handler_(decode_instance_message(body));
            }
        }
    }

    static bool connect_pipe(HANDLE pipe) {
        if (ConnectNamedPipe(pipe, nullptr) != FALSE) {
            return true;
        }
        // 客户端在 ConnectNamedPipe 之前已连上。
        return GetLastError() == ERROR_PIPE_CONNECTED;
    }

    // 用一次空连接唤醒阻塞中的 ConnectNamedPipe，使监听线程能及时退出。
    void wake_connection() const {
        const std::wstring name = pipe_name();
        for (int attempt = 0; attempt < 50; ++attempt) {
            const HANDLE pipe =
                CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe != INVALID_HANDLE_VALUE) {
                CloseHandle(pipe);
                return;
            }
            Sleep(10);
        }
    }

    void stop_listener() {
        if (!thread_.joinable()) {
            return;
        }
        stopping_ = true;
        wake_connection();
        thread_.join();
    }

    std::string app_id_;
    HANDLE mutex_ = nullptr;
    std::function<void(InstanceCommandLine)> handler_;
    std::jthread thread_;
    std::atomic<bool> stopping_{false};
};

}  // namespace

std::unique_ptr<InstanceChannel> make_instance_channel(std::string_view app_id) {
    return std::make_unique<Win32InstanceChannel>(app_id);
}

}  // namespace fns::kernel::detail
