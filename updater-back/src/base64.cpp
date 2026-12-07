#include "base64.h"

#include <array>

namespace fns::updater_back {
namespace {

constexpr std::string_view kAlphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// 反查表：0..63 合法索引，0xFF 表示非法字符。
constexpr std::array<std::uint8_t, 256> make_reverse_table() {
    std::array<std::uint8_t, 256> table{};
    table.fill(0xFF);
    for (std::size_t i = 0; i < kAlphabet.size(); ++i) {
        table[static_cast<std::size_t>(kAlphabet[i])] = static_cast<std::uint8_t>(i);
    }
    return table;
}

constexpr auto kReverse = make_reverse_table();

}  // namespace

std::string base64_encode(std::span<const std::byte> data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);

    std::size_t i = 0;
    for (; i + 3 <= data.size(); i += 3) {
        const std::uint32_t chunk = (static_cast<std::uint32_t>(data[i]) << 16) |
                                    (static_cast<std::uint32_t>(data[i + 1]) << 8) |
                                    static_cast<std::uint32_t>(data[i + 2]);
        out.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 6) & 0x3F]);
        out.push_back(kAlphabet[chunk & 0x3F]);
    }

    const std::size_t rest = data.size() - i;
    if (rest == 1) {
        const std::uint32_t chunk = static_cast<std::uint32_t>(data[i]) << 16;
        out.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
        out.push_back('=');
        out.push_back('=');
    } else if (rest == 2) {
        const std::uint32_t chunk = (static_cast<std::uint32_t>(data[i]) << 16) |
                                    (static_cast<std::uint32_t>(data[i + 1]) << 8);
        out.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 6) & 0x3F]);
        out.push_back('=');
    }
    return out;
}

std::expected<std::vector<std::byte>, UpdateError> base64_decode(std::string_view text) {
    if (text.size() % 4 != 0) {
        return std::unexpected(UpdateError::InvalidBase64);
    }

    std::vector<std::byte> out;
    out.reserve(text.size() / 4 * 3);

    for (std::size_t i = 0; i < text.size(); i += 4) {
        std::uint32_t chunk = 0;
        int padding = 0;
        for (std::size_t j = 0; j < 4; ++j) {
            const char c = text[i + j];
            if (c == '=') {
                // 填充只允许出现在最后 4 字节组，且只能是末位或末两位。
                const bool tail_group = (i + 4 == text.size());
                if (!tail_group || j < 2) {
                    return std::unexpected(UpdateError::InvalidBase64);
                }
                ++padding;
                chunk <<= 6;
                continue;
            }
            if (padding != 0) {
                return std::unexpected(UpdateError::InvalidBase64);
            }
            const auto value = kReverse[static_cast<std::uint8_t>(c)];
            if (value == 0xFF) {
                return std::unexpected(UpdateError::InvalidBase64);
            }
            chunk = (chunk << 6) | value;
        }

        out.push_back(static_cast<std::byte>((chunk >> 16) & 0xFF));
        if (padding < 2) {
            out.push_back(static_cast<std::byte>((chunk >> 8) & 0xFF));
        }
        if (padding < 1) {
            out.push_back(static_cast<std::byte>(chunk & 0xFF));
        }
    }
    return out;
}

}  // namespace fns::updater_back
