#pragma once

#include <cstddef>
#include <cstdint>

namespace fns::ipc {

// 协议魔数 "FNS1" 的小端序解释：内存字节依次为 'F' 'N' 'S' '1'。
inline constexpr std::uint32_t kMagic = 0x31534E46u;
inline constexpr std::uint8_t kVersion = 1;
inline constexpr std::uint32_t kMaxFrame = 64u * 1024u * 1024u;  // 64 MiB
inline constexpr std::size_t kHeaderSize = 20;

enum class FrameType : std::uint8_t {
    Invoke = 1,
    Response = 2,
    Event = 3,
    Error = 4,
    Cancel = 5,
    Hello = 6,
};

enum FrameFlags : std::uint16_t {
    kCompressed = 1u << 0,
    kBinary = 1u << 1,
    kOneWay = 1u << 2,
    kChunked = 1u << 3,
};

// 内存布局的镜像描述；编解码不依赖该结构体的内存布局，逐字段按小端读写。
struct FrameHeader {
    std::uint32_t magic = kMagic;
    std::uint8_t version = kVersion;
    std::uint8_t type = 0;
    std::uint16_t flags = 0;
    std::uint32_t id = 0;
    std::uint32_t method_len = 0;
    std::uint32_t payload_len = 0;
};

}  // namespace fns::ipc
