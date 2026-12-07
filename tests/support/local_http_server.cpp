#include "local_http_server.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// winsock2.h 会带入 windows.h；不挡 min/max 宏会炸掉 std::min 调用。
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace fns_test_support {
namespace {

void close_socket(socket_handle handle) {
#ifdef _WIN32
    ::closesocket(static_cast<SOCKET>(handle));
#else
    ::close(static_cast<int>(handle));
#endif
}

// 返回 false 表示连接已断（含客户端提前取消）。
bool send_all(socket_handle client, const char* data, std::size_t size) {
    std::size_t sent = 0;
    while (sent < size) {
        const int remaining = static_cast<int>(size - sent);
#ifdef _WIN32
        const int written = ::send(static_cast<SOCKET>(client), data + sent, remaining, 0);
#else
        // MSG_NOSIGNAL：客户端中途关连接时以错误返回，不让 SIGPIPE 打死测试进程。
        const int written = ::send(static_cast<int>(client), data + sent, remaining, MSG_NOSIGNAL);
#endif
        if (written <= 0) {
            return false;
        }
        sent += static_cast<std::size_t>(written);
    }
    return true;
}

void linger_reset(socket_handle client) {
    linger opt{};
    opt.l_onoff = 1;
    opt.l_linger = 0;
    ::setsockopt(static_cast<int>(client), SOL_SOCKET, SO_LINGER,
                 reinterpret_cast<const char*>(&opt), sizeof(opt));
}

}  // namespace

LocalHttpServer::LocalHttpServer() {
#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return;
    }
#endif
    listen_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_ == kInvalidSocket) {
        return;
    }
    int reuse = 1;
    ::setsockopt(static_cast<int>(listen_), SOL_SOCKET, SO_REUSEADDR,
                 reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (::bind(static_cast<int>(listen_), reinterpret_cast<sockaddr*>(&address), sizeof(address)) !=
            0 ||
        ::listen(static_cast<int>(listen_), 16) != 0) {
        close_socket(listen_);
        listen_ = kInvalidSocket;
        return;
    }
#ifdef _WIN32
    int length = sizeof(address);
#else
    socklen_t length = sizeof(address);
#endif
    if (::getsockname(static_cast<int>(listen_), reinterpret_cast<sockaddr*>(&address), &length) !=
        0) {
        close_socket(listen_);
        listen_ = kInvalidSocket;
        return;
    }
    port_ = ntohs(address.sin_port);
    thread_ = std::thread([this] { serve(); });
}

LocalHttpServer::LocalHttpServer(std::string body) : LocalHttpServer() {
    RouteSpec route;
    route.body = std::move(body);
    routes_["/fenestra-body"] = std::move(route);
}

LocalHttpServer::~LocalHttpServer() {
    stop_.store(true);
    if (thread_.joinable()) {
        thread_.join();
    }
    if (listen_ != kInvalidSocket) {
        close_socket(listen_);
    }
#ifdef _WIN32
    WSACleanup();
#endif
}

void LocalHttpServer::add_route(std::string path, RouteSpec route) {
    std::lock_guard<std::mutex> lock(mutex_);
    routes_[std::move(path)] = std::move(route);
}

void LocalHttpServer::serve() {
    while (!stop_.load()) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(static_cast<int>(listen_), &readable);
        timeval timeout{0, 100000};  // 100ms：留出检查 stop_ 的窗口。
#ifdef _WIN32
        const int ready = ::select(0, &readable, nullptr, nullptr, &timeout);
#else
        const int ready =
            ::select(static_cast<int>(listen_) + 1, &readable, nullptr, nullptr, &timeout);
#endif
        if (ready <= 0) {
            continue;
        }
        const socket_handle client =
            static_cast<socket_handle>(::accept(static_cast<int>(listen_), nullptr, nullptr));
        if (client == kInvalidSocket) {
            continue;
        }
        handle_client(client);
        close_socket(client);
    }
}

void LocalHttpServer::handle_client(socket_handle client) {
    char buffer[2048];
    std::string request;
    while (request.find("\r\n\r\n") == std::string::npos) {
        const int received =
            static_cast<int>(::recv(static_cast<int>(client), buffer, sizeof(buffer), 0));
        if (received <= 0) {
            return;
        }
        request.append(buffer, static_cast<std::size_t>(received));
        if (request.size() > 65536) {
            return;
        }
    }

    std::string path = "/";
    if (request.rfind("GET ", 0) == 0) {
        const std::size_t space = request.find(' ', 4);
        path = request.substr(4, space == std::string::npos ? std::string::npos : space - 4);
    }
    RouteSpec route;
    bool matched = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto found = routes_.find(path);
        if (found != routes_.end()) {
            route = found->second;  // 拷贝出锁，避免与后续 add_route 竞争引用。
            matched = true;
        }
    }
    if (!matched) {
        route.status = 404;
        route.status_text = "Not Found";
        route.body = "missing-route";
    }

    std::string head = "HTTP/1.1 " + std::to_string(route.status) + " " + route.status_text +
                       "\r\nContent-Type: application/octet-stream\r\n";
    if (route.chunked) {
        head += "Transfer-Encoding: chunked\r\n";
    } else {
        // 截断路径也在头里承诺完整长度：客户端必须靠断连报错，而不是"块够即成功"。
        head += "Content-Length: " + std::to_string(route.body.size()) + "\r\n";
    }
    if (!route.location.empty()) {
        head += "Location: " + route.location + "\r\n";
    }
    head += "Connection: close\r\n\r\n";
    if (!send_all(client, head.data(), head.size())) {
        return;
    }

    const std::size_t limit =
        route.truncate_at > 0 ? std::min(route.truncate_at, route.body.size()) : route.body.size();
    std::size_t offset = 0;
    while (offset < limit) {
        const std::size_t piece = std::min(route.chunk_bytes, limit - offset);
        std::string out;
        if (route.chunked) {
            char prefix[32];
            const int len = std::snprintf(prefix, sizeof(prefix), "%zx\r\n", piece);
            out.append(prefix, static_cast<std::size_t>(len));
            out.append(route.body, offset, piece);
            out += "\r\n";
        } else {
            out.assign(route.body, offset, piece);
        }
        if (!send_all(client, out.data(), out.size())) {
            return;
        }
        offset += piece;
        if (route.chunk_delay_ms > 0 && offset < limit) {
            std::this_thread::sleep_for(std::chrono::milliseconds(route.chunk_delay_ms));
        }
    }

    if (route.truncate_at > 0 && route.truncate_at < route.body.size()) {
        // 半截 body 后强制 RST：模拟连接被掐断的截断流。
        linger_reset(client);
        return;
    }
    if (route.chunked) {
        static constexpr char kEnd[] = "0\r\n\r\n";
        send_all(client, kEnd, sizeof(kEnd) - 1);
    }
}

}  // namespace fns_test_support
