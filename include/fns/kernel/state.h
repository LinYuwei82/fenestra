#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace fns::kernel {

// 简单持久化键值状态：内存映射 + JSON 文件；保存时写临时文件后原子替换。
class StateStore {
   public:
    explicit StateStore(std::filesystem::path file);

    // 读取并解析文件；文件不存在或格式非法时返回 false 且不修改内存状态。
    bool load();

    // 原子写回文件；父目录不存在时自动创建。
    bool save() const;

    std::optional<std::string> get(std::string_view key) const;
    void set(std::string_view key, std::string_view value);
    void erase(std::string_view key);

    std::size_t size() const noexcept;
    const std::filesystem::path& path() const noexcept;

   private:
    std::filesystem::path file_;
    std::map<std::string, std::string, std::less<>> values_;
};

}  // namespace fns::kernel
