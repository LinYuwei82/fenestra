#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

#include "fns/ipc/error.h"
#include "fns/ipc/frame.h"

namespace fns::ipc {

// 解码结果：method 与 payload 指向调用方传入的缓冲区，生命周期与输入一致。
struct FrameView {
    FrameType type{};
    std::uint16_t flags = 0;
    std::uint32_t id = 0;
    std::string_view method;
    std::span<const std::byte> payload;
};

std::size_t encoded_size(const FrameView& frame) noexcept;

// 将 frame 编码进 out，返回写入字节数；out 不足时返回 BufferTooSmall。
std::expected<std::size_t, Error> encode(std::span<std::byte> out, const FrameView& frame) noexcept;

// 从 in 解码一帧；不持有输入，返回视图引用同一缓冲区。
std::expected<FrameView, Error> decode(std::span<const std::byte> in) noexcept;

}  // namespace fns::ipc
