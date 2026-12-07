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

// 暴露给前端的命令。`fns gen bindings src/commands.h generated` 会生成
// 注册表（C++）与前端绑定（TypeScript）；fns init 已自动生成过一次。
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
    config.start_url = "app://localhost/index.html";

#if defined(_WIN32)
    auto platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
    auto platform = fns::kernel::make_cocoa_platform();
#else
    auto platform = fns::kernel::make_x11_platform();
#endif

    fns::kernel::Runtime runtime(config, std::move(platform));

    // 生成命令必须在 initialize 之前注册：页面首帧的调用可能早于主循环。
    // greet 未声明 capability 时生成器默认 app.greet，默认拒绝策略下需显式放行。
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

if(WIN32)
    # fns_platform 不会自动完成这两项；新 Windows 工程默认开箱即用。
    fns_copy_webview2_loader(@NAME@)
    fns_make_gui_app(@NAME@)
endif()
)CMAKE";

// #9 WP4：脚手架随带 Fenestra.toml 样例。安全面（shell/http/permissions）全部
// 注释态出场——「配置没写＝命令不存在」是默认拒绝的一部分，模板不替应用开闸。
constexpr std::string_view kProjectTomlTemplate = R"TOML(# Fenestra.toml — 应用声明式配置（解析子集，全键参考 docs/api.md §8）。
# 未知 section/键、未闭合数组都会带行号报错；未写的键用框架默认值。

[app]
name = "@NAME@"

[build]
frontend_dir = "frontend"
entry = "index.html"

[permissions]
default_allow = false
# allow = "fs.read, shell.execute, http.fetch"   # 能力按命令名逐条授予（deny 在后覆盖）

# —— shell 外部程序/sidecar（不声明＝shell.* 命令不存在；参数不拼 shell 命令行）——
# [[shell.allowed]]
# name = "git"
# path = "git"
# resolve = "path"                # 裸命令名必须显式允许 PATH 解析
# args = ["log", "-1", "--format=%h"]
# [[shell.allowed]]
# name = "foo-cli"
# path = "$APPDIR/bin/foo-cli"    # sidecar＝捆绑资源，$APPDIR＝应用目录（注册期展开）
# args = ["--json", "{0}"]        # 字面段逐字比对；{n} 占位段接受任意单个参数

# —— http.fetch 框架代理（独立于 [security] CSP 白名单；重定向逐跳复验）——
# [http]
# allowed_hosts = ["https://api.example.com"]    # scheme://host[:port] 精确 origin
# max_response_bytes = 2097152                   # 超限截断置 truncated

# —— fns build 捆绑资源＝$APPDIR 落盘（src 相对项目根，dest 相对应用目录）——
# [[package.resources]]
# src = "tools/foo-cli"
# dest = "bin/foo-cli"

# —— fns release 一条龙（#10；口径 docs/catchup-release-chain.md §3/§5）——
# [release]
# targets = ["dmg", "zip", "nsis", "deb", "appimage"]  # 非当前平台项标灰跳过（Q1）
# channel = "stable"
# secret_key_ref = "env:FNS_SIGNING_KEY_FILE"           # 前缀白名单 env:VAR | file:PATH；env: 的值＝私钥文件路径
# public_key = "0000000000000000000000000000000000000000000000000000000000000000"  # 64-hex 钉扎公钥，可入库
# github_repo = "owner/name"                            # 缺省取 git remote 探测
# tag_prefix = "v"
# notarize_profile = "fns-notary"                       # 可选；mac 公证 keychain-profile
# notes_file = "CHANGELOG.md"                           # 可选；Release 正文
# trust_tier = "high"                                   # 可选；缺省 high＝上面的密钥口径必填。写 "simple" 且不配 secret_key_ref＝零凭据发布（清单不签名，客户端 Simple 档吃摘要＋包体签名），配了引用即回到签名通道
# 私钥放项目目录外；若就近存放须被 .gitignore 覆盖（追加 *.key.hex 与 secrets/），否则 fns release 停手
)TOML";

}  // namespace

bool scaffold_project(const std::string& app_name, const fs::path& dir, std::string& error) {
    const std::string main_cpp = replace_all(kProjectMainTemplate, "@NAME@", app_name);
    const std::string cmake = replace_all(kProjectCMakeTemplate, "@NAME@", app_name);
    const std::string toml = replace_all(kProjectTomlTemplate, "@NAME@", app_name);
    if (!write_text(dir / "CMakeLists.txt", cmake) ||
        !write_text(dir / "src" / "main.cpp", main_cpp) ||
        !write_text(dir / "Fenestra.toml", toml)) {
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
    // TypeScript 绑定直接生成到 frontend 内，前端可按相对路径 import；
    // C++ 注册表仍留在 generated/ 供 CMake 引用。
    if (fns::cmdgen::generate(dir / "src" / "commands.h", dir / "generated", false,
                              dir / "frontend" / "src" / "generated") != 0) {
        error = "cannot generate bindings from src/commands.h";
        return false;
    }
    return true;
}

}  // namespace fns::cli
