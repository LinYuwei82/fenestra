#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "fns/kernel/single_instance.h"

namespace fns::kernel::detail {

// 单条转发消息上限，防止恶意对端撑爆内存。
constexpr std::size_t kMaxInstancePayload = 1u << 20;
// 转发时等待主实例开始监听的超时与轮询间隔。
constexpr int kInstanceConnectRetryMs = 2000;
constexpr int kInstanceRetryIntervalMs = 20;

// 把 app_id 归一化为可安全用于管道 / 套接字路径的字符集。
std::string sanitized_instance_id(std::string_view app_id);

// 载荷格式：4 字节小端长度 + 每个参数以 '\0' 结尾的 UTF-8 文本。
bool encode_instance_message(const InstanceCommandLine& args, std::string& out);
InstanceCommandLine decode_instance_message(std::string_view body);

// 平台传输通道：命名管道（Windows）或 UNIX 域套接字（POSIX），负责锁与报文收发。
class InstanceChannel {
   public:
    virtual ~InstanceChannel() = default;

    virtual InstanceState acquire() = 0;
    virtual bool listen(std::function<void(InstanceCommandLine)> handler) = 0;
    virtual bool forward(const InstanceCommandLine& args) const = 0;
    // 让位（relaunch 交接）：停止监听并释放主导权，幂等。POSIX 的锁本就不跨
    // exec（FD_CLOEXEC），供统一编排；Windows 必须在 CreateProcessW 前调用，
    // 否则新进程会撞上仍存活的互斥体被误判为 Secondary。
    virtual void release() = 0;
};

std::unique_ptr<InstanceChannel> make_instance_channel(std::string_view app_id);

}  // namespace fns::kernel::detail
