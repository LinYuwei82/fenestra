#include "fns/ipc/base64.h"

#include <array>
#include <cstdint>
#include <vector>

namespace fns::ipc {
namespace {

constexpr std::string_view kAlphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int decode_char(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

}  // namespace

std::string base64_encode(std::span<const std::byte> data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);

    std::size_t index = 0;
    while (index + 2 < data.size()) {
        const std::uint32_t block = (static_cast<std::uint32_t>(data[index]) << 16) |
                                    (static_cast<std::uint32_t>(data[index + 1]) << 8) |
                                    static_cast<std::uint32_t>(data[index + 2]);
        out.push_back(kAlphabet[(block >> 18) & 0x3F]);
        out.push_back(kAlphabet[(block >> 12) & 0x3F]);
        out.push_back(kAlphabet[(block >> 6) & 0x3F]);
        out.push_back(kAlphabet[block & 0x3F]);
        index += 3;
    }

    const std::size_t remaining = data.size() - index;
    if (remaining == 1) {
        const std::uint32_t block = static_cast<std::uint32_t>(data[index]) << 16;
        out.push_back(kAlphabet[(block >> 18) & 0x3F]);
        out.push_back(kAlphabet[(block >> 12) & 0x3F]);
        out.push_back('=');
        out.push_back('=');
    } else if (remaining == 2) {
        const std::uint32_t block = (static_cast<std::uint32_t>(data[index]) << 16) |
                                    (static_cast<std::uint32_t>(data[index + 1]) << 8);
        out.push_back(kAlphabet[(block >> 18) & 0x3F]);
        out.push_back(kAlphabet[(block >> 12) & 0x3F]);
        out.push_back(kAlphabet[(block >> 6) & 0x3F]);
        out.push_back('=');
    }
    return out;
}

std::optional<std::vector<std::byte>> base64_decode(std::string_view text) {
    if (text.size() % 4 != 0) {
        return std::nullopt;
    }

    std::vector<std::byte> out;
    out.reserve(text.size() / 4 * 3);

    for (std::size_t index = 0; index < text.size(); index += 4) {
        const bool last = index + 4 == text.size();
        std::array<int, 4> values{};
        int padding = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            const char c = text[index + i];
            if (c == '=' && last && i >= 2) {
                values[i] = 0;
                ++padding;
                continue;
            }
            const int value = decode_char(c);
            if (value < 0) {
                return std::nullopt;
            }
            values[i] = value;
        }
        const std::uint32_t block = (static_cast<std::uint32_t>(values[0]) << 18) |
                                    (static_cast<std::uint32_t>(values[1]) << 12) |
                                    (static_cast<std::uint32_t>(values[2]) << 6) |
                                    static_cast<std::uint32_t>(values[3]);
        out.push_back(static_cast<std::byte>((block >> 16) & 0xFF));
        if (padding < 2) {
            out.push_back(static_cast<std::byte>((block >> 8) & 0xFF));
        }
        if (padding < 1) {
            out.push_back(static_cast<std::byte>(block & 0xFF));
        }
    }
    return out;
}

}  // namespace fns::ipc
