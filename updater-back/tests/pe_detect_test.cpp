#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "apply_detail.h"
#include "fns/updater_back/apply.h"
#include "fns/updater_back/error.h"

// fenestra#17 WP1：PE 字节判定跨平台单测（合成 fixture，不依赖 Windows API）。
// run_silent_installer 的 Windows 侧拒绝路径在 _WIN32 分支内直测；
// 全链路真机判据在 H255 验收轮（docs/updater-win-apply.md §8）。

namespace {

using namespace fns::updater_back;
namespace fs = std::filesystem;

int g_failures = 0;
fs::path g_temp;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

void write_bytes(const fs::path& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

// 合成最小 PE：MZ + e_lfanew(0x80) + "PE\0" + Machine。
std::string make_pe_image(std::uint16_t machine) {
    std::string bytes(0x100, '\0');
    bytes[0] = 'M';
    bytes[1] = 'Z';
    const std::uint32_t lfanew = 0x80;
    bytes[0x3C] = static_cast<char>(lfanew & 0xFF);
    bytes[0x3D] = static_cast<char>((lfanew >> 8) & 0xFF);
    bytes[lfanew] = 'P';
    bytes[lfanew + 1] = 'E';
    bytes[lfanew + 4] = static_cast<char>(machine & 0xFF);
    bytes[lfanew + 5] = static_cast<char>((machine >> 8) & 0xFF);
    return bytes;
}

void test_pe_positive() {
    const fs::path amd64 = g_temp / "pe_amd64.exe";
    write_bytes(amd64, make_pe_image(0x8664));
    CHECK(detail::is_pe_executable(amd64));

    const fs::path i386 = g_temp / "pe_i386.exe";
    write_bytes(i386, make_pe_image(0x014C));
    CHECK(detail::is_pe_executable(i386));

    const fs::path arm64 = g_temp / "pe_arm64.exe";
    write_bytes(arm64, make_pe_image(0xAA64));
    CHECK(detail::is_pe_executable(arm64));
}

void test_pe_negative() {
    // 非目标架构（IA-64）判假。
    const fs::path itanium = g_temp / "pe_ia64.exe";
    write_bytes(itanium, make_pe_image(0x0200));
    CHECK(!detail::is_pe_executable(itanium));

    // zip 载荷（mac 更新包形态投喂 Windows 的缺陷母题）判假。
    std::string zip_payload = "PK\x03\x04";
    zip_payload.append(0x120, 'z');
    const fs::path zip_as_exe = g_temp / "mac_package.exe";
    write_bytes(zip_as_exe, zip_payload);
    CHECK(!detail::is_pe_executable(zip_as_exe));

    // 无 MZ 头。
    const fs::path no_mz = g_temp / "no_mz.exe";
    write_bytes(no_mz, std::string(0x200, 'A'));
    CHECK(!detail::is_pe_executable(no_mz));

    // MZ 但 e_lfanew 越界。
    std::string far_lfanew(0x40, '\0');
    far_lfanew[0] = 'M';
    far_lfanew[1] = 'Z';
    far_lfanew[0x3C] = static_cast<char>(0xFF);
    far_lfanew[0x3D] = static_cast<char>(0xFF);
    const fs::path lfanew_far = g_temp / "lfanew_far.exe";
    write_bytes(lfanew_far, far_lfanew);
    CHECK(!detail::is_pe_executable(lfanew_far));

    // MZ 且 e_lfanew 合法，但该处无 PE 签名。
    std::string no_pe = make_pe_image(0x8664);
    no_pe[0x80] = 'X';
    const fs::path bad_sig = g_temp / "bad_sig.exe";
    write_bytes(bad_sig, no_pe);
    CHECK(!detail::is_pe_executable(bad_sig));

    // 截断与空文件、文件不存在。
    const fs::path truncated = g_temp / "truncated.exe";
    write_bytes(truncated, "MZ");
    CHECK(!detail::is_pe_executable(truncated));

    const fs::path empty = g_temp / "empty.exe";
    write_bytes(empty, "");
    CHECK(!detail::is_pe_executable(empty));

    const fs::path missing = g_temp / "missing.exe";
    CHECK(!detail::is_pe_executable(missing));
}

#if defined(_WIN32)
// Windows 默认执行路径：#17 确定性拒绝（PE 字节为准）＋#23 扩展名放宽。
void test_installer_rejection() {
    // 合成 PE 字节过关（#23 后扩展名不再拦），起进程与否交给 OS 映像校验：
    // 193 族→NotExecutable、其余启动拒绝→IoError，Win200 真机实测＝IoError。
    // 契约只钉「绝不假成功」；确定性拒绝面由下一用例（非 PE 字节）承担。
    const fs::path txt = g_temp / "payload.txt";
    write_bytes(txt, make_pe_image(0x8664));
    auto fake_pe = detail::run_silent_installer(txt, "/S", std::chrono::milliseconds{});
    CHECK(!fake_pe.has_value());

    // 非 PE 字节（zip 载荷）即便名为 .exe 仍在起进程前确定性拒绝。
    const fs::path zip_as_exe = g_temp / "reject_package.exe";
    std::string zip_payload = "PK\x03\x04";
    zip_payload.append(0x120, 'z');
    write_bytes(zip_as_exe, zip_payload);
    auto not_pe = detail::run_silent_installer(zip_as_exe, "/S", std::chrono::milliseconds{});
    CHECK(!not_pe.has_value());
    CHECK(not_pe.error() == UpdateError::NotExecutable);
}

// fenestra#23 成功链：真 PE 字节＋非 .exe 缓存名 → 扩展名不再参与判定，
// 起进程并回真退出码。对 #23 前代码（扩展名硬门）此用例必红。
void test_installer_extension_relaxed() {
#if defined(_MSC_VER)
    // MSVC /WX 下 getenv＝C4996（fns_apply_warnings），走 _dupenv_s。
    char* env = nullptr;
    std::size_t env_len = 0;
    _dupenv_s(&env, &env_len, "WINDIR");
    const std::string windir = env != nullptr ? env : "C:\\Windows";
    std::free(env);
#else
    const char* windir_raw = std::getenv("WINDIR");
    const std::string windir = windir_raw != nullptr ? windir_raw : "C:\\Windows";
#endif
    const fs::path cmd = fs::path(windir) / "System32" / "cmd.exe";
    if (!fs::exists(cmd)) {
        std::fprintf(stderr, "SKIP ext-relaxed: cmd.exe not found\n");
        return;
    }
    const fs::path pkg_zip = g_temp / "pkg.zip";
    std::error_code ec;
    fs::copy_file(cmd, pkg_zip, fs::copy_options::overwrite_existing, ec);
    CHECK(!ec);
    auto ok = detail::run_silent_installer(pkg_zip, "/c exit", std::chrono::seconds{30});
    CHECK(ok.has_value());
    if (ok.has_value()) {
        CHECK(*ok == 0);
    }
}
#endif

}  // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    g_temp = fs::temp_directory_path() / "fns_pe_detect_test";
    std::error_code ec;
    fs::remove_all(g_temp, ec);
    fs::create_directories(g_temp, ec);

    test_pe_positive();
    test_pe_negative();
#if defined(_WIN32)
    test_installer_rejection();
    test_installer_extension_relaxed();
#endif

    fs::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("pe_detect_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "pe_detect_test: %d failure(s)\n", g_failures);
    return 1;
}
