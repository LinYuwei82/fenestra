#pragma once

#include <expected>
#include <filesystem>

#include "fns/updater/error.h"

namespace fns::updater {

// 安装已下载并验签的更新包（download_now 的产物）：
// - Linux：当前运行形态为 AppImage 时原地替换——通过 APPIMAGE 环境变量定位
//   自身，包复制为同目录 `<name>.new` 后 rename 交换；旧文件保留为
//   `<name>.old`，可执行位继承。
// - macOS：包为包含 .app bundle 的 zip（ditto 解包）。按当前可执行文件向上
//   定位 bundle 目录并交换；旧目录保留为 `<name>.old`。
// - Windows：无统一安装布局，暂不支持安装，返回 ApplyUnsupported。
// DEB/RPM 等系统包明确不在此列：请走系统包管理器，框架不负责。
// 返回安装后的应用产物路径（AppImage 文件 / .app bundle 目录）。
std::expected<std::filesystem::path, UpdateError> apply_update(
    const std::filesystem::path& package_path);

// 以可执行文件路径重启应用（POSIX 上 execv 替换当前进程，成功时不返回；
// macOS 传 bundle 内 Contents/MacOS 下的可执行文件）。失败返回 false。
bool relaunch(const std::filesystem::path& executable);

}  // namespace fns::updater
