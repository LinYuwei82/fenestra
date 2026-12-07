// WP-5 安装层之一：PE 映像字节判定（#17 门的 v2 重写）。
// 全部用合成 fixture，不依赖 Windows；真机 Windows 面另有 dispatch 档。
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "apply_detail.h"

namespace fs = std::filesystem;

int g_failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++g_failures;                                                 \
        }                                                                 \
    } while (0)

namespace {

void put_u16(std::vector<unsigned char>& buf, std::size_t at, std::uint16_t v) {
    buf[at] = static_cast<unsigned char>(v & 0xFF);
    buf[at + 1] = static_cast<unsigned char>(v >> 8);
}

void put_u32(std::vector<unsigned char>& buf, std::size_t at, std::uint32_t v) {
    buf[at] = static_cast<unsigned char>(v & 0xFF);
    buf[at + 1] = static_cast<unsigned char>((v >> 8) & 0xFF);
    buf[at + 2] = static_cast<unsigned char>((v >> 16) & 0xFF);
    buf[at + 3] = static_cast<unsigned char>((v >> 24) & 0xFF);
}

// 造一枚最小 PE：MZ ＋ e_lfanew 指向的 "PE\0" ＋ 指定 Machine，尾部填到指定长度。
std::vector<unsigned char> pe(std::uint16_t machine, std::uint32_t e_lfanew = 0x40,
                              std::size_t total = 0x80) {
    std::vector<unsigned char> buf(total, 0);
    buf[0] = 'M';
    buf[1] = 'Z';
    put_u32(buf, 0x3C, e_lfanew);
    // 桩自己也不能越界写：e_lfanew 落在文件外时只留 DOS 头，由被试代码判假。
    if (static_cast<std::size_t>(e_lfanew) + 4 <= total) {
        buf[e_lfanew] = 'P';
        buf[e_lfanew + 1] = 'E';
        buf[e_lfanew + 2] = 0;
        buf[e_lfanew + 3] = 0;
    }
    if (static_cast<std::size_t>(e_lfanew) + 6 <= total) {
        put_u16(buf, e_lfanew + 4, machine);
    }
    return buf;
}

fs::path write_blob(const fs::path& dir, const std::string& name,
                    const std::vector<unsigned char>& bytes) {
    const fs::path path = dir / name;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    return path;
}

}  // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "fns-pe-probe-test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    // 三种目标架构都算可执行映像。
    CHECK(fns::updater::detail::is_pe_executable(write_blob(dir, "amd64.exe", pe(0x8664))));
    CHECK(fns::updater::detail::is_pe_executable(write_blob(dir, "i386.exe", pe(0x014C))));
    CHECK(fns::updater::detail::is_pe_executable(write_blob(dir, "arm64.exe", pe(0xAA64))));

    // 非目标架构判假：Itanium 与「COFF 目标文件」（Machine 合法但没 PE 签名）都拒。
    CHECK(!fns::updater::detail::is_pe_executable(write_blob(dir, "ia64.exe", pe(0x0200))));

    // 缺 MZ 头。
    auto no_mz = pe(0x8664);
    no_mz[0] = 'X';
    CHECK(!fns::updater::detail::is_pe_executable(write_blob(dir, "no_mz.exe", no_mz)));

    // PE 签名不对（改了 e_lfanew 处的第二个字节）。
    auto bad_sig = pe(0x8664);
    bad_sig[0x41] = 'X';
    CHECK(!fns::updater::detail::is_pe_executable(write_blob(dir, "bad_sig.exe", bad_sig)));

    // e_lfanew 越界：字节判定必须自己否掉，不能让 seek 把流搞坏后按「读不到」蒙混。
    CHECK(!fns::updater::detail::is_pe_executable(
        write_blob(dir, "far.exe", pe(0x8664, 0x400, 0x80))));
    // e_lfanew 回绕成最大值（0xFFFFFFFF）——旧写法的静默漏判点。
    CHECK(!fns::updater::detail::is_pe_executable(
        write_blob(dir, "wrap.exe", pe(0x8664, 0xFFFFFFFF, 0x80))));

    // 尾巴不够读完 PE 签名＋Machine（差一字节）。
    auto short_pe = pe(0x8664, 0x40, 0x44);
    CHECK(!fns::updater::detail::is_pe_executable(write_blob(dir, "short.exe", short_pe)));

    // 太短连 DOS 头都不完整。
    std::vector<unsigned char> tiny = {'M', 'Z'};
    CHECK(!fns::updater::detail::is_pe_executable(write_blob(dir, "tiny.exe", tiny)));

    // 纯文本伪装成 .exe（改扩展名不管用，字节为准）。
    const std::string script = "@echo off\r\necho not a real installer\r\n";
    std::vector<unsigned char> text(script.begin(), script.end());
    CHECK(!fns::updater::detail::is_pe_executable(write_blob(dir, "script.exe", text)));

    // 文件不存在＝判假而不是崩。
    CHECK(!fns::updater::detail::is_pe_executable(dir / "missing.exe"));

    fs::remove_all(dir, ec);
    std::printf("pe_probe_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
