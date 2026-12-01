#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace fns::kernel {

// 资源读取抽象：path 为相对虚拟根的逻辑路径。
class AssetProvider {
   public:
    virtual ~AssetProvider() = default;

    // 读取成功返回二进制内容；越界、不存在或非法路径返回空。
    virtual std::optional<std::string> load(std::string_view path) const = 0;
};

// 以 root 为边界的目录资源提供者：拒绝绝对路径与 ".." 引起的目录逃逸。
std::unique_ptr<AssetProvider> make_directory_asset_provider(std::filesystem::path root);

}  // namespace fns::kernel
