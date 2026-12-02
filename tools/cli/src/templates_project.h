#pragma once

#include <filesystem>
#include <string>

namespace fns::cli {

// 写入工程骨架（CMakeLists.txt 与 src/main.cpp）；失败时写入 error。
bool scaffold_project(const std::string& app_name, const std::filesystem::path& dir,
                      std::string& error);

// 写入开箱即用的示例命令（src/commands.h/.cpp 的 greet）并运行绑定生成器，
// 产出 generated/command_registry.gen.cpp 与 generated/bindings.gen.ts。
bool scaffold_commands(const std::filesystem::path& dir, std::string& error);

}  // namespace fns::cli
