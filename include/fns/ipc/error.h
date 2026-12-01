#pragma once

#include <cstdint>
#include <string_view>

namespace fns::ipc {

enum class Errc : std::uint8_t {
    None = 0,
    BufferTooSmall,
    BadMagic,
    UnsupportedVersion,
    InvalidType,
    FrameTooLarge,
    Truncated,
};

struct Error {
    Errc code = Errc::None;
    std::string_view message;
};

constexpr std::string_view to_string(Errc code) noexcept {
    switch (code) {
        case Errc::None: return "none";
        case Errc::BufferTooSmall: return "buffer too small";
        case Errc::BadMagic: return "bad magic";
        case Errc::UnsupportedVersion: return "unsupported version";
        case Errc::InvalidType: return "invalid frame type";
        case Errc::FrameTooLarge: return "frame too large";
        case Errc::Truncated: return "truncated frame";
    }
    return "unknown";
}

}  // namespace fns::ipc
