// 本地回环 HTTP/1.1 测试服务：tests/ 与 updater/tests/ 两侧共用，防复制漂移；不依赖更新模块。
// 只做够用的 GET 子集：按 path 路由、Content-Length 或 chunked 交付、
// 分块限速写出、SO_LINGER 零超时 RST 掐断。仅测试使用，不做并发服务。
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace fns_test_support {

// 平台无关的 socket 句柄（Windows 下承载 SOCKET，POSIX 下为 int）。
using socket_handle = std::intptr_t;
inline constexpr socket_handle kInvalidSocket = -1;

struct RouteSpec {
    int status = 200;
    std::string status_text = "OK";
    // body/location 给显式默认初值：gcc 的 -Werror=missing-field-initializers 把
    // 无 NSDMI 的省略成员判错（designated init 省略也报），MSVC/clang 不报＝
    // CI unix Build 红判例（@6616a3f）。
    std::string body{};
    // 非空＝随响应写出 Location 头（重定向用例，#9 WP2 fetch 逐跳环）。
    std::string location{};
    bool chunked = false;         // Transfer-Encoding: chunked，不出 Content-Length。
    std::size_t truncate_at = 0;  // >0：只交付前 N 字节后 RST 掐断（头里仍承诺完整长度）。
    std::size_t chunk_bytes = 32768;
    int chunk_delay_ms = 5;  // 块间小憩，促使回环口分多块送达。
};

class LocalHttpServer {
   public:
    LocalHttpServer();
    // http_body_test 兼容：/fenestra-body 固定 200 + body。
    explicit LocalHttpServer(std::string body);
    ~LocalHttpServer();

    LocalHttpServer(const LocalHttpServer&) = delete;
    LocalHttpServer& operator=(const LocalHttpServer&) = delete;

    void add_route(std::string path, RouteSpec route);
    bool ok() const { return listen_ != kInvalidSocket && port_ != 0; }
    std::uint16_t port() const { return port_; }
    std::string url(std::string_view path = "/fenestra-body") const {
        return "http://127.0.0.1:" + std::to_string(port_) + std::string(path);
    }

   private:
    void serve();
    void handle_client(socket_handle client);

    std::map<std::string, RouteSpec> routes_;
    std::mutex mutex_;
    socket_handle listen_ = kInvalidSocket;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

}  // namespace fns_test_support
