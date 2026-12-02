#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace fns::cli {

// 内置前端模板：plain（原生 HTML/JS）与 Vite 工程
// （vue、react、vanilla-ts、vue-ts、react-ts、svelte）。
std::string_view template_names();

// 模板名是否受支持。
bool is_known_template(std::string_view name);

// 删除内置模板已知的前端文件；切换模板时先清理，避免两套骨架混存。
void remove_template_frontend_files(const std::filesystem::path& frontend);

// 按模板写入前端文件；未知模板返回 false 并写入 error。
bool write_frontend_template(std::string_view name, const std::filesystem::path& frontend,
                             const std::string& app_name, std::string& error);

// 工程骨架与示例命令的脚手架见 templates_project.h。

}  // namespace fns::cli
