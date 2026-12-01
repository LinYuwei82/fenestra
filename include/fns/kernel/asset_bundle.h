#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "fns/kernel/asset.h"

namespace fns::kernel {

// 内嵌资源的存储方式；清单中逐项记录，运行时按需解压。
enum class AssetCompression : std::uint8_t {
    None = 0,
    Zstd = 1,
};

// 生成代码中的资源清单条目；data 指向静态字节数组。
struct AssetEntry {
    std::string_view logical_path;
    const std::uint8_t* data = nullptr;
    // 字节数组长度（压缩后）。
    std::size_t stored_size = 0;
    // 原始长度；None 时必须与 stored_size 相同。
    std::size_t original_size = 0;
    AssetCompression compression = AssetCompression::None;
};

// 编译期是否链接了 zstd；未启用时 Zstd 条目加载返回空。
bool zstd_available() noexcept;

// 依据清单构造只读资源提供者。清单非法（路径越界、尺寸不一致等）时返回 nullptr。
std::unique_ptr<AssetProvider> make_asset_bundle(std::vector<AssetEntry> entries);

}  // namespace fns::kernel
