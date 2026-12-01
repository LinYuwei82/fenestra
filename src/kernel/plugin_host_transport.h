#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace fns::kernel::detail {

// 宿主进程通道：主进程侧为双向管道/套接字，宿主侧为标准输入输出。
class HostTransport {
   public:
    virtual ~HostTransport() = default;

    // 阻塞读取；返回字节数，0 表示对端关闭，-1 表示通道错误。
    virtual std::ptrdiff_t read(std::span<std::byte> out) = 0;

    // 写满整个缓冲区；失败返回 false。
    virtual bool write_all(std::span<const std::byte> bytes) = 0;

    // 关闭写入方向，让对端读到 EOF 后自行退出。
    virtual void close_write() = 0;

    // 关闭父端全部句柄；应在等待子进程退出后调用。
    virtual void close() = 0;

    // 强制终止子进程；幂等，宿主侧无操作。
    virtual void terminate() = 0;

    // 等待子进程退出；超时返回 false。
    virtual bool wait(int timeout_ms) = 0;
};

// 宿主进程启动参数：可执行文件、日志路径、心跳与资源上限（0/空表示关闭）。
struct HostProcessArgs {
    std::filesystem::path executable;
    std::filesystem::path log_path;
    int heartbeat_ms = 0;
    int max_memory_mb = 0;
    int max_cpu_seconds = 0;
};

// 拉起宿主可执行文件并接管其 stdin/stdout；失败返回 nullptr 并填充 error。
std::unique_ptr<HostTransport> spawn_host_process(const HostProcessArgs& args, std::string& error);

// 宿主进程侧：使用进程标准输入输出。
std::unique_ptr<HostTransport> make_stdio_transport();

}  // namespace fns::kernel::detail
