#pragma once

#include <filesystem>

namespace fns::cli {

// 把前端目录嵌入为 C++ 资源表（zstd 压缩 + 清单）。
int command_embed(const std::filesystem::path& frontend, const std::filesystem::path& output);

// 默认压缩内嵌资源；--no-compress 可关闭（未链接 zstd 时自动退化为原样存储）。
void set_compress_assets(bool enabled);

}  // namespace fns::cli
