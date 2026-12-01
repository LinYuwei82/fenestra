#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace fns::cli {

// 内置前端模板：plain（原生 HTML/JS）、vue、react（Vite 工程）。
std::string_view template_names();

// 模板名是否受支持。
bool is_known_template(std::string_view name);

// 按模板写入前端文件；未知模板返回 false 并写入 error。
bool write_frontend_template(std::string_view name, const std::filesystem::path& frontend,
                             const std::string& app_name, std::string& error);

// 写入工程骨架（CMakeLists.txt 与 src/main.cpp）；失败时写入 error。
bool scaffold_project(const std::string& app_name, const std::filesystem::path& dir,
                      std::string& error);

}  // namespace fns::cli
