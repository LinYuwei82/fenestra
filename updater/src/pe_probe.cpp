#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>

#include "apply_detail.h"

namespace fns::updater::detail {
namespace {

namespace fs = std::filesystem;

// DOS 头里 e_lfanew 的字段偏移（IMAGE_DOS_HEADER）。
constexpr std::streamoff kELfanewOffset = 0x3C;
// e_lfanew 之后要读：PE 签名 4 字节 + Machine 2 字节。
constexpr std::streamoff kPeRecordSize = 6;

std::uint16_t read_u16(const unsigned char* p) {
    return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t read_u32(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

}  // namespace

bool is_pe_executable(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    unsigned char dos[static_cast<std::size_t>(kELfanewOffset) + 4] = {};
    in.read(reinterpret_cast<char*>(dos), static_cast<std::streamsize>(sizeof(dos)));
    if (in.gcount() < static_cast<std::streamsize>(sizeof(dos))) {
        return false;  // 连 DOS 头都不完整
    }
    if (dos[0] != 'M' || dos[1] != 'Z') {
        return false;
    }
    const std::uint32_t e_lfanew = read_u32(dos + kELfanewOffset);
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    // e_lfanew 由文件内容给出，必须先证它落在文件内再 seek：
    // 越界或回绕（0xFFFFFFFF）都判假，否则 seekg 会把流置坏并被当成「读不到」而漏判。
    if (e_lfanew > static_cast<std::uint32_t>(size) ||
        static_cast<std::streamoff>(e_lfanew) + kPeRecordSize > size) {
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
    // Machine 白名单：只接受目标可执行映像架构。乱码、目标文件（OBJ）与
    // 非目标架构（如 Itanium 0x0200）一律判假——「是 PE」不等于「能跑」。
    switch (read_u16(pe + 4)) {
        case 0x014C:  // IMAGE_FILE_MACHINE_I386
        case 0x8664:  // IMAGE_FILE_MACHINE_AMD64
        case 0xAA64:  // IMAGE_FILE_MACHINE_ARM64
            return true;
        default:
            return false;
    }
}

}  // namespace fns::updater::detail
