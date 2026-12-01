#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace fns::kernel {

// 轻量国际化：按语言保存 key -> 文本；查找顺序为当前语言 -> 回退语言 -> key 本身。
class Translator {
   public:
    void add_messages(std::string_view locale, std::map<std::string, std::string> messages);

    // 读取 key=value 行格式的语言文件；文件不可读返回 false。
    bool load_file(std::string_view locale, const std::filesystem::path& path);

    void set_locale(std::string_view locale);
    void set_fallback(std::string_view fallback);

    std::string_view locale() const noexcept;
    std::string_view fallback() const noexcept;

    std::string tr(std::string_view key) const;
    std::size_t message_count(std::string_view locale) const;

   private:
    std::map<std::string, std::map<std::string, std::string, std::less<>>, std::less<>> locales_;
    std::string locale_ = "en";
    std::string fallback_ = "en";
};

}  // namespace fns::kernel
