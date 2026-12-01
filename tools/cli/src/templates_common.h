#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace fns::cli::detail {

// 单个模板文件：相对 frontend/ 的路径与内容。
struct TemplateFile {
    const char* path;
    std::string_view content;
};

// 简单字符串替换，用于 @NAME@ / @SLUG@ 与 Vite 配置里的插件占位符。
std::string replace_all(std::string_view text, std::string_view token, std::string_view value);

// npm 包名只允许小写字母、数字、连字符与下划线。
std::string slugify(std::string_view name);

// 写文件并自动创建父目录。
bool write_text(const std::filesystem::path& path, std::string_view content);

// 替换 @NAME@ / @SLUG@ 后把模板写入 frontend 目录。
bool write_files(const std::vector<TemplateFile>& files, const std::filesystem::path& frontend,
                 const std::string& app_name);

}  // namespace fns::cli::detail
