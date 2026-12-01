#pragma once

#include <filesystem>

namespace fns::cli {

// 图标生成：读取一张源图，输出多尺寸 icon.ico、icon.icns 与 png/ 目录。
// 成功返回 0；失败时向 stderr 打印原因并返回非零。
int generate_icons(const std::filesystem::path& source, const std::filesystem::path& output_dir);

}  // namespace fns::cli
