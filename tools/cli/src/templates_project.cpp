#include "templates_project.h"

#include <string>
#include <string_view>

#include "cmdgen/generator.h"
#include "templates_common.h"

namespace fns::cli {
namespace {

namespace fs = std::filesystem;

using detail::replace_all;
using detail::write_text;

constexpr std::string_view kCommandsHeader = R"CPP(#pragma once
#include <string>

#ifndef FNS_COMMAND
#define FNS_COMMAND
#endif

                                                   // 暴露给前端的命令。`fns gen bindings
                                                   // src/commands.h generated` 会生成
                                                   // 注册表（C++）与前端绑定（TypeScript）；fns
                                                   // init 已自动生成过一次。
                                                   FNS_COMMAND
                                                   std::string greet(const std::string& name);
)CPP";

constexpr std::string_view kCommandsSource = R"CPP(#include "commands.h"

                                                   std::string greet(const std::string& name) {
                                                       return "Hello, " + name + "! (from C++)";
                                                   }
)CPP";

constexpr std::string_view kProjectMainTemplate = R"CPP(#include <memory>
#include <utility>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

                                                        namespace fns::gen {
                                                        std::unique_ptr<::fns::kernel::AssetProvider> make_embedded_assets();
                                                        void register_commands(::fns::kernel::CommandRegistry& registry);
                                                        }  // namespace fns::gen

                                                        int main() {
                                                            fns::kernel::RuntimeConfig config;
                                                            config.window.title = "@NAME@";
                                                            config.asset_provider = fns::gen::make_embedded_assets();
                                                            config.start_url =
                                                                "app://localhost/"
                                                                "index.html";

#if defined(_WIN32)
                                                            auto platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
                                                            auto platform = fns::kernel::make_cocoa_platform();
#else
                                                            auto platform = fns::kernel::make_x11_platform();
#endif

                                                            fns::kernel::Runtime runtime(config, std::move(platform));

                                                            // 生成命令必须在 initialize
                                                            // 之前注册：页面首帧的调用可能早于主循环。
                                                            // greet 未声明 capability 时生成器默认
                                                            // app.greet，默认拒绝策略下需显式放行。
                                                            fns::gen::register_commands(runtime.commands());
                                                            runtime.security().allow("app.greet");

                                                            if (!runtime.initialize()) {
                                                                return 1;
                                                            }
                                                            return runtime.run();
                                                        }
)CPP";

constexpr std::string_view kProjectCMakeTemplate = R"CMAKE(cmake_minimum_required(VERSION 3.28)
project(@NAME@ LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

# FENESTRA_ROOT 指向 Fenestra 仓库根目录（CMake 变量或环境变量）。
if(NOT FENESTRA_ROOT)
    set(FENESTRA_ROOT "$ENV{FENESTRA_ROOT}")
endif()
if(NOT FENESTRA_ROOT)
    message(FATAL_ERROR "请设置 FENESTRA_ROOT 指向 Fenestra 仓库")
endif()

add_subdirectory(${FENESTRA_ROOT} fenestra)

add_executable(@NAME@
    src/main.cpp
    src/commands.cpp
    generated/assets.gen.cpp
    generated/command_registry.gen.cpp
)
# command_registry.gen.cpp 以相对路径 include "commands.h"。
target_include_directories(@NAME@ PRIVATE src)
target_link_libraries(@NAME@ PRIVATE fns_kernel fns_platform)
)CMAKE";

}  // namespace

bool scaffold_project(const std::string& app_name, const fs::path& dir, std::string& error) {
    const std::string main_cpp = replace_all(kProjectMainTemplate, "@NAME@", app_name);
    const std::string cmake = replace_all(kProjectCMakeTemplate, "@NAME@", app_name);
    if (!write_text(dir / "CMakeLists.txt", cmake) ||
        !write_text(dir / "src" / "main.cpp", main_cpp)) {
        error = "cannot scaffold " + dir.string();
        return false;
    }
    return true;
}

bool scaffold_commands(const fs::path& dir, std::string& error) {
    std::error_code ec;
    fs::create_directories(dir / "generated", ec);
    if (!write_text(dir / "src" / "commands.h", kCommandsHeader) ||
        !write_text(dir / "src" / "commands.cpp", kCommandsSource)) {
        error = "cannot scaffold commands into " + dir.string();
        return false;
    }
    if (fns::cmdgen::generate(dir / "src" / "commands.h", dir / "generated", false) != 0) {
        error = "cannot generate bindings from src/commands.h";
        return false;
    }
    return true;
}

}  // namespace fns::cli
