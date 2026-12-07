#pragma once

// 模块内部拆分件：apply 的平台实现与纯字节判据。单独暴露只为让用例能直接注入
// 「当前路径／当前 bundle」，不构成公共 API。

#include <chrono>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "fns/updater/apply.h"
#include "fns/updater/error.h"

namespace fns::updater::detail {

// AppImage 原地替换（Linux）：current＝APPIMAGE 指向的当前文件。
std::expected<std::filesystem::path, UpdateError> replace_appimage(
    const std::filesystem::path& package, const std::filesystem::path& current);

// .app bundle 交换（macOS）：package＝含 .app 的 zip，current_bundle＝当前 bundle 目录。
std::expected<std::filesystem::path, UpdateError> swap_app_bundle(
    const std::filesystem::path& package, const std::filesystem::path& current_bundle);

// 绿色包整树替换：package＝目录，install_root＝目标根。
std::expected<std::filesystem::path, UpdateError> replace_tree(
    const std::filesystem::path& package, const std::filesystem::path& install_root);

// PE 可执行映像判定（跨平台纯字节，可单测）：MZ 头 + e_lfanew 处的 "PE\0" +
// Machine ∈ {I386, AMD64, ARM64}。NSIS 默认执行路径用它否掉「改了扩展名的乱码文件」。
bool is_pe_executable(const std::filesystem::path& path);

// 装后校验（M-A～M-E）：安装器退出 0 之后运行。全部通过返回 installed_path，
// 任一不过＝ApplyVerifyFailed。
std::expected<std::filesystem::path, UpdateError> verify_installed(const NsisOptions& options);

#if defined(_WIN32)
// UTF-8 → UTF-16 与 MSVCRT 命令行引号规则：relaunch 与默认执行路径共用。
std::wstring utf8_to_wide(std::string_view text);
std::wstring quote_windows_arg(std::wstring_view arg);

// 默认版本回读：VS_VERSION_INFO 的 FileVersion，格式化为「major.minor.patch」（build 段忽略）。
std::expected<std::string, UpdateError> default_version_probe(const std::filesystem::path& exe);

// 默认执行路径：非 PE＝NotExecutable 确定性拒绝；否则 CreateProcessW 同步等退出取真退出码
// （杜绝经 cmd.exe 关联程序打开造成的假成功）。超时或启动失败＝IoError。
std::expected<int, UpdateError> run_silent_installer(const std::filesystem::path& package,
                                                     std::string_view silent_args,
                                                     std::chrono::milliseconds wait_timeout);
#endif

}  // namespace fns::updater::detail
