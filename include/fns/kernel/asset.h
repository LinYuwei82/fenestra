#pragma once

#include <filesystem>
#include <map>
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

// 解析 app:// URL 为逻辑路径（无前导斜杠，已做百分号解码）。
// 支持 app://localhost/index.html、app://host/a.js?v=1 等形式；
// 非 app:// 协议、包含反斜杠或 ".." 越界的输入返回空。
std::optional<std::string> asset_path_from_url(std::string_view url);

// 按扩展名返回 MIME；未知扩展名回退 application/octet-stream。
std::string_view mime_type_for(std::string_view path);

// 以 root 为边界的目录资源提供者：拒绝绝对路径与 ".." 引起的目录逃逸。
std::unique_ptr<AssetProvider> make_directory_asset_provider(std::filesystem::path root);

// 内存资源提供者：键为逻辑路径，供内嵌资源与测试使用。
std::unique_ptr<AssetProvider> make_memory_asset_provider(
    std::map<std::string, std::string> assets);

}  // namespace fns::kernel
