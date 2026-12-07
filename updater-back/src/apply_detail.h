#pragma once

// 模块内部实现：apply_update 的平台拆分，单独暴露供 apply_test 注入当前路径。

#include <chrono>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "fns/updater_back/apply.h"
#include "fns/updater_back/error.h"

namespace fns::updater_back::detail {

// AppImage 原地替换（Linux）：current 为 APPIMAGE 指向的当前文件。
std::expected<std::filesystem::path, UpdateError> replace_appimage(
    const std::filesystem::path& package, const std::filesystem::path& current);

// .app bundle 交换（macOS）：package 为含 .app bundle 的 zip，
// current_bundle 为当前 bundle 目录。
std::expected<std::filesystem::path, UpdateError> swap_app_bundle(
    const std::filesystem::path& package, const std::filesystem::path& current_bundle);

// 绿色包整树替换：package 为目录，install_root 为目标根目录。
std::expected<std::filesystem::path, UpdateError> replace_tree(
    const std::filesystem::path& package, const std::filesystem::path& install_root);

// PE 可执行映像判定（fenestra#17，跨平台纯字节解析，可单测）：
// MZ 头 + e_lfanew 指向的 "PE\0" 签名 + Machine ∈ {I386, AMD64, ARM64}。
bool is_pe_executable(const std::filesystem::path& path);

// NSIS 装后校验（fenestra#17 §4.2 闸门 M-A~M-E，跨平台可单测）：安装器退出 0
// 之后运行——installed_path 必填 → 存在性 → expected_version 非空时版本回读并按
// parse_version 语义比对。全部通过返回 installed_path，任一失败 ApplyVerifyFailed。
std::expected<std::filesystem::path, UpdateError> verify_installed(const NsisOptions& options);

#if defined(_WIN32)
// UTF-8 → UTF-16 与 MSVCRT 命令行引号规则（#25 教训）：relaunch 与默认执行路径共用。
std::wstring utf8_to_wide(const std::string& text);
std::wstring quote_windows_arg(std::wstring_view arg);

// 默认版本回读：VerQueryValueW\VS_VERSION_INFO 的 FileVersion，格式化为
// "major.minor.patch"（build 段忽略）；读不到返回 IoError，由校验层归入 M-D。
std::expected<std::string, UpdateError> default_version_probe(const std::filesystem::path& exe);

// NSIS 默认执行路径（fenestra#17，#23 放宽）：PE 字节为准——非 PE → NotExecutable
// 确定性拒绝；本地缓存名非 .exe 仅记 stderr warn，不再拒绝。
// 否则 CreateProcessW 同步等待安装器退出并返回真退出码。
// wait_timeout 为 0 表示 INFINITE；超时或启动失败（非映像格式类）返回 IoError。
std::expected<int, UpdateError> run_silent_installer(const std::filesystem::path& package,
                                                     std::string_view silent_args,
                                                     std::chrono::milliseconds wait_timeout);
#endif

}  // namespace fns::updater_back::detail
