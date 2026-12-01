#include "fns/ipc/frame_codec.h"

#include <cstring>
#include <limits>

namespace fns::ipc {
namespace {

// std::expected 的 unexpected 构造函数是 explicit，这里统一用 unexpect 原地构造。
template <class T>
std::expected<T, Error> fail(Errc code, std::string_view message) noexcept {
    return std::expected<T, Error>(std::unexpect, Error{code, message});
}

void put_u16(std::byte* p, std::uint16_t v) noexcept {
    p[0] = static_cast<std::byte>(v & 0xFFu);
    p[1] = static_cast<std::byte>((v >> 8) & 0xFFu);
}

void put_u32(std::byte* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::byte>(v & 0xFFu);
    p[1] = static_cast<std::byte>((v >> 8) & 0xFFu);
    p[2] = static_cast<std::byte>((v >> 16) & 0xFFu);
    p[3] = static_cast<std::byte>((v >> 24) & 0xFFu);
}

std::uint16_t get_u16(const std::byte* p) noexcept {
    return static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[0]) |
                                      (static_cast<std::uint16_t>(p[1]) << 8));
}

std::uint32_t get_u32(const std::byte* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

bool valid_type(std::uint8_t value) noexcept {
    return value >= static_cast<std::uint8_t>(FrameType::Invoke) &&
           value <= static_cast<std::uint8_t>(FrameType::Hello);
}

}  // namespace

std::size_t encoded_size(const FrameView& frame) noexcept {
    return kHeaderSize + frame.method.size() + frame.payload.size();
}

std::expected<std::size_t, Error> encode(std::span<std::byte> out,
                                         const FrameView& frame) noexcept {
    const std::size_t method_len = frame.method.size();
    const std::size_t payload_len = frame.payload.size();

    if (method_len > kMaxFrame || payload_len > kMaxFrame) {
        return fail<std::size_t>(Errc::FrameTooLarge, "field exceeds kMaxFrame");
    }
    if (method_len > std::numeric_limits<std::uint32_t>::max() ||
        payload_len > std::numeric_limits<std::uint32_t>::max()) {
        return fail<std::size_t>(Errc::FrameTooLarge, "length overflow");
    }

    const std::size_t total = kHeaderSize + method_len + payload_len;
    if (total > kMaxFrame) {
        return fail<std::size_t>(Errc::FrameTooLarge, "frame exceeds kMaxFrame");
    }
    if (out.size() < total) {
        return fail<std::size_t>(Errc::BufferTooSmall, "output buffer too small");
    }

    std::byte* p = out.data();
    put_u32(p + 0, kMagic);
    p[4] = static_cast<std::byte>(kVersion);
    p[5] = static_cast<std::byte>(static_cast<std::uint8_t>(frame.type));
    put_u16(p + 6, frame.flags);
    put_u32(p + 8, frame.id);
    put_u32(p + 12, static_cast<std::uint32_t>(method_len));
    put_u32(p + 16, static_cast<std::uint32_t>(payload_len));

    if (method_len != 0) {
        std::memcpy(p + kHeaderSize, frame.method.data(), method_len);
    }
    if (payload_len != 0) {
        std::memcpy(p + kHeaderSize + method_len, frame.payload.data(), payload_len);
    }
    return total;
}

std::expected<FrameView, Error> decode(std::span<const std::byte> in) noexcept {
    if (in.size() < kHeaderSize) {
        return fail<FrameView>(Errc::Truncated, "shorter than header");
    }

    const std::byte* p = in.data();
    if (get_u32(p + 0) != kMagic) {
        return fail<FrameView>(Errc::BadMagic, "magic mismatch");
    }

    const auto version = static_cast<std::uint8_t>(p[4]);
    if (version != kVersion) {
        return fail<FrameView>(Errc::UnsupportedVersion, "version mismatch");
    }

    const auto type_raw = static_cast<std::uint8_t>(p[5]);
    if (!valid_type(type_raw)) {
        return fail<FrameView>(Errc::InvalidType, "unknown frame type");
    }

    const std::uint16_t flags = get_u16(p + 6);
    const std::uint32_t id = get_u32(p + 8);
    const std::uint32_t method_len = get_u32(p + 12);
    const std::uint32_t payload_len = get_u32(p + 16);

    if (method_len > kMaxFrame || payload_len > kMaxFrame) {
        return fail<FrameView>(Errc::FrameTooLarge, "field exceeds kMaxFrame");
    }

    const std::uint64_t total =
        static_cast<std::uint64_t>(kHeaderSize) + method_len + payload_len;
    if (total > kMaxFrame) {
        return fail<FrameView>(Errc::FrameTooLarge, "frame exceeds kMaxFrame");
    }
    if (in.size() < total) {
        return fail<FrameView>(Errc::Truncated, "declared length exceeds buffer");
    }

    FrameView view;
    view.type = static_cast<FrameType>(type_raw);
    view.flags = flags;
    view.id = id;
    view.method =
        std::string_view{reinterpret_cast<const char*>(p + kHeaderSize), method_len};
    view.payload = in.subspan(kHeaderSize + method_len, payload_len);
    return view;
}

}  // namespace fns::ipc
