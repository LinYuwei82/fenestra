// 回归：完整下载响应（状态码 + body）必须在调用线程读取。
// 崩溃根因是 MRC 下 completion handler 写入 __block ObjC 对象不 retain，
// 回调的 autorelease pool 回收后 Worker 线程再读 body 即 use-after-free。
// 本测试用本地 HTTP 服务提供真实 body，并在 Worker 线程调用同步 get，
// 反复校验返回的 std::string 内容完整——跨线程不再依赖任何 ObjC 对象。
#include "fns/updater/http.h"

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <string>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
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

namespace {

#ifdef _WIN32
using socket_handle = SOCKET;
constexpr socket_handle kInvalidSocket = INVALID_SOCKET;
void close_socket(socket_handle handle) { closesocket(handle); }
#else
using socket_handle = int;
constexpr socket_handle kInvalidSocket = -1;
void close_socket(socket_handle handle) { ::close(handle); }
#endif

// 最小 HTTP/1.1 服务：只处理 GET，回固定 body 后关闭连接。
// 目的不是实现 HTTP，而是让下载路径拿到一份真实的响应体。
class LocalHttpServer {
   public:
    explicit LocalHttpServer(std::string body) : body_(std::move(body)) {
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
        setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse),
                   sizeof(reuse));

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;
        if (::bind(listen_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
            ::listen(listen_, 8) != 0) {
            close_socket(listen_);
            listen_ = kInvalidSocket;
            return;
        }
#ifdef _WIN32
        int length = sizeof(address);
#else
        socklen_t length = sizeof(address);
#endif
        if (getsockname(listen_, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
            close_socket(listen_);
            listen_ = kInvalidSocket;
            return;
        }
        port_ = ntohs(address.sin_port);
        thread_ = std::thread([this] { serve(); });
    }

    ~LocalHttpServer() {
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

    LocalHttpServer(const LocalHttpServer&) = delete;
    LocalHttpServer& operator=(const LocalHttpServer&) = delete;

    bool ok() const { return listen_ != kInvalidSocket && port_ != 0; }

    std::string url() const {
        return "http://127.0.0.1:" + std::to_string(port_) + "/fenestra-body";
    }

   private:
    void serve() {
        while (!stop_.load()) {
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(listen_, &readable);
            timeval timeout{0, 100000};  // 100ms：留出检查 stop_ 的窗口。
#ifdef _WIN32
            const int ready = ::select(0, &readable, nullptr, nullptr, &timeout);
#else
            const int ready = ::select(listen_ + 1, &readable, nullptr, nullptr, &timeout);
#endif
            if (ready <= 0) {
                continue;
            }
            const socket_handle client = ::accept(listen_, nullptr, nullptr);
            if (client == kInvalidSocket) {
                continue;
            }
            handle_client(client);
            close_socket(client);
        }
    }

    void handle_client(socket_handle client) {
        char buffer[2048];
        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos) {
            const int received = static_cast<int>(::recv(client, buffer, sizeof(buffer), 0));
            if (received <= 0) {
                return;
            }
            request.append(buffer, static_cast<std::size_t>(received));
            if (request.size() > 65536) {
                return;
            }
        }
        std::string response = "HTTP/1.1 200 OK\r\n";
        response += "Content-Type: application/octet-stream\r\n";
        response += "Content-Length: " + std::to_string(body_.size()) + "\r\n";
        response += "Connection: close\r\n\r\n";
        response += body_;

        std::size_t sent = 0;
        while (sent < response.size()) {
            const auto remaining = static_cast<int>(response.size() - sent);
            const int written =
                static_cast<int>(::send(client, response.data() + sent, remaining, 0));
            if (written <= 0) {
                return;
            }
            sent += static_cast<std::size_t>(written);
        }
    }

    std::string body_;
    socket_handle listen_ = kInvalidSocket;
    unsigned short port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

}  // namespace

int main() {
    // 带高位字节的大 body：既能覆盖分块读取，也能暴露截断/悬垂读取。
    std::string expected;
    expected.reserve(256 * 1024);
    for (std::size_t i = 0; i < 256 * 1024; ++i) {
        expected.push_back(static_cast<char>((i * 31) % 251));
    }

    LocalHttpServer server(expected);
    if (!server.ok()) {
        std::fprintf(stderr, "http_body: 本地 HTTP 服务启动失败\n");
        return 1;
    }

    const auto client = fns::updater::make_system_http_client();
    if (client == nullptr) {
        std::fprintf(stderr, "http_body: make_system_http_client 返回空\n");
        return 1;
    }

    constexpr int kIterations = 24;
    for (int i = 0; i < kIterations; ++i) {
        std::expected<fns::updater::HttpResponse, fns::updater::UpdateError> result =
            std::unexpected(fns::updater::UpdateError::Network);
        // 在 Worker 线程调用同步 get：返回后在这里读取 status/body。
        std::thread worker([&] { result = client->get(server.url()); });
        worker.join();

        if (!result) {
            if (result.error() == fns::updater::UpdateError::UnsupportedPlatform) {
                std::puts("http_body: 跳过（平台未提供 HTTP 实现）");
                return 0;
            }
            std::fprintf(stderr, "http_body: 第 %d 次请求失败\n", i);
            return 1;
        }
        if (result->status != 200) {
            std::fprintf(stderr, "http_body: 第 %d 次状态码为 %d\n", i, result->status);
            return 1;
        }
        if (result->body != expected) {
            std::fprintf(stderr, "http_body: 第 %d 次 body 不完整（%zu / %zu 字节）\n", i,
                         result->body.size(), expected.size());
            return 1;
        }
    }
    return 0;
}
