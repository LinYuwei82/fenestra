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

// 生成模板中 @FNS_CLIENT_VERSION@ 的 npm 版本范围。
std::string client_dependency_version();

// 替换 @NAME@ / @SLUG@ / @FNS_CLIENT_VERSION@ 后把模板写入 frontend 目录。
bool write_files(const std::vector<TemplateFile>& files, const std::filesystem::path& frontend,
                 const std::string& app_name);

// 生成 Vite 配置（所有前端模板共用）：@IMPORT@ / @PLUGINS@ 占位符。
std::string make_vite_config(std::string_view import_line, std::string_view plugins);

// window.__fns 的最小 TypeScript 声明（供 TS 模板在 strict 模式下直调 IPC）。
extern const std::string_view kFnsDts;

}  // namespace fns::cli::detail
