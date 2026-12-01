#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "fns/ipc/frame.h"
#include "fns/ipc/frame_codec.h"

namespace fns::kernel::detail {

// 宿主协议帧的所有权副本：读取缓冲会被复用，因此解码后立即复制 method 与 payload。
struct OwnedFrame {
    ipc::FrameType type{};
    std::uint16_t flags = 0;
    std::uint32_t id = 0;
    std::string method;
    std::string payload;
};

std::uint32_t read_u32(const std::byte* p) noexcept;

// 增量帧读取器：append 任意字节流，next 返回完整帧；不足一帧时返回 nullopt。
// 协议错误（magic/长度/类型）置 failed，调用方应视为通道断开。
class FrameReader {
   public:
    void append(std::span<const std::byte> bytes);
    std::optional<OwnedFrame> next();

    bool failed() const noexcept { return failed_; }

   private:
    void compact();

    std::vector<std::byte> buffer_;
    std::size_t offset_ = 0;
    bool failed_ = false;
};

// 按小端协议头编码一帧；method/payload 仅在本函数内被读取。
std::vector<std::byte> encode_frame(ipc::FrameType type, std::uint32_t id, std::string_view method,
                                    std::string_view payload);

}  // namespace fns::kernel::detail
