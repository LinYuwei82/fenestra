#include "fns/kernel/asset_bundle.h"

#include <map>
#include <optional>
#include <string>
#include <utility>

#if defined(FENESTRA_HAS_ZSTD)
#include <zstd.h>
#endif

namespace fns::kernel {
namespace {

// 与目录资源提供者保持一致的单文件上限，避免清单被误配置成超大内存分配。
constexpr std::size_t kMaxAssetBytes = 64u * 1024u * 1024u;

bool is_safe_logical_path(std::string_view path) noexcept {
    if (path.empty() || path.size() > 4096 || path.front() == '/' || path.front() == '\\') {
        return false;
    }
    for (const char c : path) {
        if (c == '\\' || c == ':' || c == '\0') {
            return false;
        }
    }
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t end = path.find('/', start);
        const std::string_view segment =
            end == std::string_view::npos ? path.substr(start) : path.substr(start, end - start);
        if (segment.empty() || segment == "." || segment == "..") {
            return false;
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return true;
}

class BundleAssetProvider final : public AssetProvider {
   public:
    explicit BundleAssetProvider(std::map<std::string, AssetEntry, std::less<>> entries)
        : entries_(std::move(entries)) {}

    std::optional<std::string> load(std::string_view path) const override {
        const auto found = entries_.find(path);
        if (found == entries_.end()) {
            return std::nullopt;
        }
        const AssetEntry& entry = found->second;
        if (entry.compression == AssetCompression::None) {
            if (entry.stored_size == 0) {
                return std::string();
            }
            return std::string(reinterpret_cast<const char*>(entry.data), entry.stored_size);
        }
#if defined(FENESTRA_HAS_ZSTD)
        if (entry.original_size == 0) {
            return std::string();
        }
        std::string out(entry.original_size, '\0');
        const std::size_t written =
            ZSTD_decompress(out.data(), out.size(), entry.data, entry.stored_size);
        if (ZSTD_isError(written) || written != entry.original_size) {
            return std::nullopt;
        }
        return out;
#else
        // 构建期未链接 zstd：压缩条目无法解压，按缺失处理而不是返回错误数据。
        return std::nullopt;
#endif
    }

   private:
    std::map<std::string, AssetEntry, std::less<>> entries_;
};

}  // namespace

bool zstd_available() noexcept {
#if defined(FENESTRA_HAS_ZSTD)
    return true;
#else
    return false;
#endif
}

std::unique_ptr<AssetProvider> make_asset_bundle(std::vector<AssetEntry> entries) {
    std::map<std::string, AssetEntry, std::less<>> table;
    for (const AssetEntry& entry : entries) {
        if (!is_safe_logical_path(entry.logical_path)) {
            return nullptr;
        }
        if (entry.compression != AssetCompression::None &&
            entry.compression != AssetCompression::Zstd) {
            return nullptr;
        }
        if (entry.stored_size > kMaxAssetBytes || entry.original_size > kMaxAssetBytes) {
            return nullptr;
        }
        if (entry.stored_size > 0 && entry.data == nullptr) {
            return nullptr;
        }
        if (entry.compression == AssetCompression::None &&
            entry.original_size != entry.stored_size) {
            return nullptr;
        }
        const std::string key(entry.logical_path);
        if (!table.emplace(key, entry).second) {
            return nullptr;
        }
    }
    return std::make_unique<BundleAssetProvider>(std::move(table));
}

}  // namespace fns::kernel
