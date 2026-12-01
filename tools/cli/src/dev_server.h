#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace fns::cli {

// 开发服务器只允许回环地址；0.0.0.0 与其他主机一律拒绝。
bool is_loopback_dev_host(std::string_view host);

struct DevServerOptions {
    std::filesystem::path frontend_dir;
    unsigned port = 5173;
    std::string host = "127.0.0.1";
    unsigned ready_timeout_ms = 30000;
};

// 内置 Vite 开发服务器：以 127.0.0.1 绑定启动 npm run dev，
// 等待端口就绪后可用 url() 供运行时加载；析构时终止进程。
class DevServer {
   public:
    static std::expected<DevServer, std::string> start(const DevServerOptions& options);

    ~DevServer();

    DevServer(const DevServer&) = delete;
    DevServer& operator=(const DevServer&) = delete;
    DevServer(DevServer&& other) noexcept;
    DevServer& operator=(DevServer&& other) noexcept;

    void stop();
    bool running() const noexcept;
    const std::string& url() const noexcept { return url_; }

   private:
    DevServer() = default;

#if defined(_WIN32)
    std::intptr_t process_handle_ = 0;
    unsigned long process_id_ = 0;
#else
    int process_id_ = -1;
#endif
    std::string url_;
};

}  // namespace fns::cli
