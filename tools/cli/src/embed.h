#pragma once

#include <filesystem>

namespace fns::cli {

// 把前端目录嵌入为 C++ 资源表（默认 zstd 压缩 + 清单）。
int command_embed(const std::filesystem::path& frontend, const std::filesystem::path& output);

// 压缩策略：默认 zstd；仅显式 --compress=none / --no-compress 才原样存储。
// 默认模式不可用时必须报错，不能静默退化为原样存储（发布产物会被门禁判定为未压缩）。
void set_compress_assets(bool enabled);

// 当前 fns 构建是否链接了 zstd。
bool zstd_available();

}  // namespace fns::cli
