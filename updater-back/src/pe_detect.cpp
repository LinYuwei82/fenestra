#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>

#include "apply_detail.h"

namespace fns::updater_back::detail {
namespace {

// DOS 头内 e_lfanew 字段偏移（IMAGE_DOS_HEADER.e_lfanew）。
constexpr std::streamoff kELfanewOffset = 0x3C;
// e_lfanew 之后需要 PE 签名 4 字节 + Machine 2 字节。
constexpr std::streamoff kPeRecordSize = 6;

std::uint16_t read_u16(const unsigned char* p) {
    return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t read_u32(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

}  // namespace

bool is_pe_executable(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    unsigned char dos[kELfanewOffset + 4] = {};
    in.read(reinterpret_cast<char*>(dos), static_cast<std::streamsize>(sizeof(dos)));
    if (in.gcount() < static_cast<std::streamsize>(sizeof(dos))) {
        return false;
    }
    if (dos[0] != 'M' || dos[1] != 'Z') {
        return false;
    }
    const std::uint32_t e_lfanew = read_u32(dos + kELfanewOffset);
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (static_cast<std::streamoff>(e_lfanew) + kPeRecordSize > size) {
        return false;
    }
    unsigned char pe[static_cast<std::size_t>(kPeRecordSize)] = {};
    in.seekg(static_cast<std::streamoff>(e_lfanew));
    in.read(reinterpret_cast<char*>(pe), static_cast<std::streamsize>(sizeof(pe)));
    if (in.gcount() < static_cast<std::streamsize>(sizeof(pe))) {
        return false;
    }
    if (pe[0] != 'P' || pe[1] != 'E' || pe[2] != 0 || pe[3] != 0) {
        return false;
    }
    // Machine 白名单：只接受目标可执行映像架构，乱码或非目标架构（如 Itanium）判假。
    switch (read_u16(pe + 4)) {
        case 0x014C:  // IMAGE_FILE_MACHINE_I386
        case 0x8664:  // IMAGE_FILE_MACHINE_AMD64
        case 0xAA64:  // IMAGE_FILE_MACHINE_ARM64
            return true;
        default:
            return false;
    }
}

}  // namespace fns::updater_back::detail
