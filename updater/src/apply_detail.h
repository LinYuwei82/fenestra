#pragma once

// 模块内部实现：apply_update 的平台拆分，单独暴露供 apply_test 注入当前路径。

#include <expected>
#include <filesystem>

#include "fns/updater/error.h"

namespace fns::updater::detail {

// AppImage 原地替换（Linux）：current 为 APPIMAGE 指向的当前文件。
std::expected<std::filesystem::path, UpdateError> replace_appimage(
    const std::filesystem::path& package, const std::filesystem::path& current);

// .app bundle 交换（macOS）：package 为含 .app bundle 的 zip，
// current_bundle 为当前 bundle 目录。
std::expected<std::filesystem::path, UpdateError> swap_app_bundle(
    const std::filesystem::path& package, const std::filesystem::path& current_bundle);

}  // namespace fns::updater::detail
