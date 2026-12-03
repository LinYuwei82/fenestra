#pragma once

#include <cstddef>
#include <deque>
#include <filesystem>
#include <memory>
#include <shared_mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace fns::kernel {

// 运行期临时放行表（对话框逐文件 scope，狗粮 #17 / WP5 结论）：
// 用户在原生对话框里显式确认选中的路径登记于此，fs 命令在静态 capability
// 与 roots 白名单未命中后查这张表放行。语义边界：
//   - 精确路径匹配：选中文件不连带放行其所在目录或兄弟文件；
//     选中目录（directory 模式）只放行该目录本身（可 fs.list 它）。
//   - 仅本进程有效：不落盘、不跨重启；重启后路径恢复为拒绝。
//   - 超过上限按登记顺序逐出最旧条目（近似"最早放行的先过期"）。
// 线程安全：Worker/UI 两侧并发读写。
class FsTemporaryScope {
   public:
    static constexpr std::size_t kMaxPaths = 256;

    FsTemporaryScope() = default;
    FsTemporaryScope(const FsTemporaryScope&) = delete;
    FsTemporaryScope& operator=(const FsTemporaryScope&) = delete;

    void add(const std::filesystem::path& path);
    void add(const std::vector<std::filesystem::path>& paths);

    // path 按与 add 相同的 canonical/大小写/分隔符归一后查表。
    bool contains(const std::filesystem::path& path) const;

    std::size_t size() const;
    void clear();

   private:
    // canonical 化后转 generic 分隔符；Windows 大小写不敏感再统一小写。
    // 失败（不可解析路径）退回 lexically_normal 文本。
    static std::string key_for(const std::filesystem::path& path);

    mutable std::shared_mutex mutex_;
    std::unordered_set<std::string> keys_;
    std::deque<std::string> order_;
};

}  // namespace fns::kernel
