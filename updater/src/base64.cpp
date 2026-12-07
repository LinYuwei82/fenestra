#include "base64.h"

#include <array>
#include <cstdint>

namespace fns::updater {
namespace {

// 反查表：非法字符记 0xFF，填充单独判。
std::array<int, 256> build_alphabet() {
    std::array<int, 256> table{};
    for (auto& slot : table) {
        slot = -1;
    }
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; ++i) {
        table[static_cast<unsigned char>(kAlphabet[i])] = i;
    }
    return table;
}

const std::array<int, 256>& alphabet() {
    static const std::array<int, 256> table = build_alphabet();
    return table;
}

}  // namespace

std::optional<std::vector<std::byte>> base64_decode(std::string_view text) {
    // 长度必须是 4 的倍数（含空串＝零字节）。
    if (text.size() % 4 != 0) {
        return std::nullopt;
    }
    const auto& table = alphabet();
    std::vector<std::byte> out;
    out.reserve(text.size() / 4 * 3);
    for (std::size_t i = 0; i < text.size(); i += 4) {
        const unsigned char group[4] = {static_cast<unsigned char>(text[i]),
                                        static_cast<unsigned char>(text[i + 1]),
                                        static_cast<unsigned char>(text[i + 2]),
                                        static_cast<unsigned char>(text[i + 3])};
        int values[4] = {0, 0, 0, 0};
        int pads = 0;
        for (int slot = 0; slot < 4; ++slot) {
            if (group[slot] == '=') {
                // 填充只允许出现在最后一组的尾部。
                if (i + 4 != text.size() || slot < 2) {
                    return std::nullopt;
                }
                values[slot] = -2;  // 标记填充
                ++pads;
                continue;
            }
            if (pads != 0) {
                return std::nullopt;  // 填充之后还有内容
            }
            const int value = table[group[slot]];
            if (value < 0) {
                return std::nullopt;
            }
            values[slot] = value;
        }
        const int a = values[0];
        const int b = values[1];
        const int c = values[2] == -2 ? 0 : values[2];
        const int d = values[3] == -2 ? 0 : values[3];
        if (a < 0 || b < 0) {
            return std::nullopt;
        }
        const std::uint32_t bits = (static_cast<std::uint32_t>(a) << 18) |
                                   (static_cast<std::uint32_t>(b) << 12) |
                                   (static_cast<std::uint32_t>(c) << 6) |
                                   static_cast<std::uint32_t>(d);
        out.push_back(static_cast<std::byte>((bits >> 16) & 0xFF));
        if (pads == 2) {
            // 位序：a=bits23..18，b=17..12，c=11..6，d=5..0。尾组只出 1 字节（bits23..16），
            // 故 b 的低 4 位（bits15..12）必须为 0；c/d 已被强制为 0。
            if ((bits & 0xFFFF) != 0) {
                return std::nullopt;
            }
            continue;
        }
        out.push_back(static_cast<std::byte>((bits >> 8) & 0xFF));
        if (pads == 1) {
            // 尾组 2 字节：c 的低 4 位必须为 0（d 已被强制为 0）。
            if ((bits & 0xF0) != 0) {
                return std::nullopt;
            }
            continue;
        }
        out.push_back(static_cast<std::byte>(bits & 0xFF));
    }
    return out;
}

std::string base64_encode(std::span<const std::byte> bytes) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 3 <= bytes.size(); i += 3) {
        const std::uint32_t bits = (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << 16) |
                                   (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i + 1])) << 8) |
                                   static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i + 2]));
        out.push_back(kAlphabet[(bits >> 18) & 0x3F]);
        out.push_back(kAlphabet[(bits >> 12) & 0x3F]);
        out.push_back(kAlphabet[(bits >> 6) & 0x3F]);
        out.push_back(kAlphabet[bits & 0x3F]);
    }
    const std::size_t rest = bytes.size() - i;
    if (rest == 1) {
        const std::uint32_t bits = static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << 16;
        out.push_back(kAlphabet[(bits >> 18) & 0x3F]);
        out.push_back(kAlphabet[(bits >> 12) & 0x3F]);
        out += "==";
    } else if (rest == 2) {
        const std::uint32_t bits =
            (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << 16) |
            (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i + 1])) << 8);
        out.push_back(kAlphabet[(bits >> 18) & 0x3F]);
        out.push_back(kAlphabet[(bits >> 12) & 0x3F]);
        out.push_back(kAlphabet[(bits >> 6) & 0x3F]);
        out.push_back('=');
    }
    return out;
}

}  // namespace fns::updater
