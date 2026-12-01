#pragma once

// 测试共用的 IPC 帧文本工具：把二进制帧编码为 Base64，或反向解码核对字段。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/ipc/base64.h"
#include "fns/ipc/frame_codec.h"

namespace fns::test {

struct DecodedFrame {
    fns::ipc::FrameType type{};
    std::uint32_t id = 0;
    std::string method;
    std::string payload;
};

inline std::optional<DecodedFrame> decode_text(std::string_view text) {
    const auto bytes = fns::ipc::base64_decode(text);
    if (!bytes) {
        return std::nullopt;
    }
    const auto frame = fns::ipc::decode(*bytes);
    if (!frame) {
        return std::nullopt;
    }
    DecodedFrame decoded;
    decoded.type = frame->type;
    decoded.id = frame->id;
    decoded.method = std::string(frame->method);
    decoded.payload.assign(reinterpret_cast<const char*>(frame->payload.data()),
                           frame->payload.size());
    return decoded;
}

inline std::string encode_text(fns::ipc::FrameType type, std::uint32_t id, std::string_view method,
                               std::string_view payload) {
    const fns::ipc::FrameView frame{
        type, 0, id, method,
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(payload.data()),
                                   payload.size())};
    std::vector<std::byte> buffer(fns::ipc::encoded_size(frame));
    const auto written = fns::ipc::encode(buffer, frame);
    if (!written) {
        return {};
    }
    return fns::ipc::base64_encode(
        std::span<const std::byte>(buffer.data(), static_cast<std::size_t>(*written)));
}

inline std::string invoke_text(std::uint32_t id, std::string_view method,
                               std::string_view payload) {
    return encode_text(fns::ipc::FrameType::Invoke, id, method, payload);
}

}  // namespace fns::test
