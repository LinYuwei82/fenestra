#include "dev_server.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fns::cli {
namespace {

namespace fs = std::filesystem;

char lower_ascii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool equals_ignore_case(std::string_view left, std::string_view right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (lower_ascii(left[i]) != lower_ascii(right[i])) {
            return false;
        }
    }
    return true;
}

bool has_dev_script(const fs::path& package_json) {
    std::ifstream in(package_json, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();
    // 只做轻量探测：模板 package.json 的 scripts.dev 固定为 "vite"。
    return text.find("\"dev\"") != std::string::npos;
}

#if defined(_WIN32)
void ensure_winsock() {
    static const bool ready = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    (void)ready;
}
#endif

// 尝试连接 127.0.0.1:port，200ms 超时；用于等待 Vite 就绪。
bool port_reachable(unsigned port) {
#if defined(_WIN32)
    ensure_winsock();
    SOCKET socket_handle = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket_handle == INVALID_SOCKET) {
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<unsigned short>(port));
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    u_long non_blocking = 1;
    ioctlsocket(socket_handle, FIONBIO, &non_blocking);
    const int result =
        connect(socket_handle, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    bool ready = false;
    if (result == 0) {
        ready = true;
    } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(socket_handle, &writable);
        timeval timeout{0, 200000};
        if (select(0, nullptr, &writable, nullptr, &timeout) > 0) {
            int error = 0;
            int length = sizeof(error);
            if (getsockopt(socket_handle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
                           &length) == 0 &&
                error == 0) {
                ready = true;
            }
        }
    }
    closesocket(socket_handle);
    return ready;
#else
    const int socket_handle = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket_handle < 0) {
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<unsigned short>(port));
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    const int flags = fcntl(socket_handle, F_GETFL, 0);
    fcntl(socket_handle, F_SETFL, flags | O_NONBLOCK);
    const int result =
        connect(socket_handle, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    bool ready = false;
    if (result == 0) {
        ready = true;
    } else {
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(socket_handle, &writable);
        timeval timeout{0, 200000};
        if (select(socket_handle + 1, nullptr, &writable, nullptr, &timeout) > 0) {
            int error = 0;
            socklen_t length = sizeof(error);
            if (getsockopt(socket_handle, SOL_SOCKET, SO_ERROR, &error, &length) == 0 &&
                error == 0) {
                ready = true;
            }
        }
    }
    close(socket_handle);
    return ready;
#endif
}

std::string dev_command(unsigned port) {
    // host 固定为回环地址；--strictPort 保证端口被占用时直接失败而不是漂移。
    return "npm run dev -- --host 127.0.0.1 --port " + std::to_string(port) + " --strictPort";
}

}  // namespace

bool is_loopback_dev_host(std::string_view host) {
    return equals_ignore_case(host, "127.0.0.1") || equals_ignore_case(host, "localhost");
}

std::expected<DevServer, std::string> DevServer::start(const DevServerOptions& options) {
    if (!is_loopback_dev_host(options.host)) {
        return std::unexpected("拒绝绑定 " + options.host +
                               "：开发服务器只允许 127.0.0.1 / localhost（禁止 0.0.0.0）");
    }
    if (!has_dev_script(options.frontend_dir / "package.json")) {
        return std::unexpected("前端目录未提供 npm run dev 脚本");
    }
    if (port_reachable(options.port)) {
        return std::unexpected("端口 " + std::to_string(options.port) + " 已被占用");
    }

    DevServer server;
    server.url_ = "http://127.0.0.1:" + std::to_string(options.port) + "/";
    const std::string command = dev_command(options.port);

#if defined(_WIN32)
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    std::string command_line = "cmd /c " + command;
    const std::string working_dir = options.frontend_dir.string();
    if (!CreateProcessA(nullptr, command_line.data(), nullptr, nullptr, TRUE,
                        CREATE_NEW_PROCESS_GROUP, nullptr, working_dir.c_str(), &startup,
                        &process)) {
        return std::unexpected("无法启动 npm run dev");
    }
    server.process_handle_ = reinterpret_cast<std::intptr_t>(process.hProcess);
    server.process_id_ = process.dwProcessId;
    CloseHandle(process.hThread);
#else
    const pid_t pid = fork();
    if (pid < 0) {
        return std::unexpected("无法 fork npm run dev");
    }
    if (pid == 0) {
        setpgid(0, 0);
        if (chdir(options.frontend_dir.c_str()) != 0) {
            _exit(127);
        }
        execl("/bin/sh", "sh", "-c", command.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    server.process_id_ = pid;
#endif

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(options.ready_timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (port_reachable(options.port)) {
            return server;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    server.stop();
    return std::unexpected("等待 Vite 就绪超时（" + server.url_ + "）");
}

DevServer::DevServer(DevServer&& other) noexcept {
#if defined(_WIN32)
    process_handle_ = other.process_handle_;
    process_id_ = other.process_id_;
    other.process_handle_ = 0;
    other.process_id_ = 0;
#else
    process_id_ = other.process_id_;
    other.process_id_ = -1;
#endif
    url_ = std::move(other.url_);
    other.url_.clear();
}

DevServer& DevServer::operator=(DevServer&& other) noexcept {
    if (this != &other) {
        stop();
#if defined(_WIN32)
        process_handle_ = other.process_handle_;
        process_id_ = other.process_id_;
        other.process_handle_ = 0;
        other.process_id_ = 0;
#else
        process_id_ = other.process_id_;
        other.process_id_ = -1;
#endif
        url_ = std::move(other.url_);
        other.url_.clear();
    }
    return *this;
}

DevServer::~DevServer() { stop(); }

bool DevServer::running() const noexcept {
#if defined(_WIN32)
    return process_handle_ != 0;
#else
    return process_id_ > 0;
#endif
}

void DevServer::stop() {
#if defined(_WIN32)
    if (process_handle_ == 0) {
        return;
    }
    // taskkill /T 连同子进程（node）一起终止；直接 TerminateProcess 会遗留 node。
    const std::string kill = "taskkill /PID " + std::to_string(process_id_) + " /T /F >NUL 2>&1";
    (void)std::system(kill.c_str());
    CloseHandle(reinterpret_cast<HANDLE>(process_handle_));
    process_handle_ = 0;
    process_id_ = 0;
#else
    if (process_id_ <= 0) {
        return;
    }
    kill(-process_id_, SIGTERM);
    for (int i = 0; i < 25; ++i) {
        int status = 0;
        if (waitpid(process_id_, &status, WNOHANG) == process_id_) {
            process_id_ = -1;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    kill(-process_id_, SIGKILL);
    waitpid(process_id_, nullptr, 0);
    process_id_ = -1;
#endif
}

}  // namespace fns::cli
