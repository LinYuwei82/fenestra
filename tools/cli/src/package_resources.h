// Fenestra.toml [package] resources 的构建期侧（#9 WP3）：fns build 在编译
// 成功后把声明的文件拷进产物目录（＝运行期 $APPDIR 锚点），POSIX 置可执行位。
// CLI 独立于 fns_kernel，故自带同词法子集的最小扫描（仅 [[package.resources]]）。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace fns::cli {

struct PackageResource {
    std::string src;   // 项目根相对（构建期解析，可无扩展名，Win 自动试 .exe）。
    std::string dest;  // 产物目录相对；src 命中 .exe 时 dest 自动补 .exe。
};

// 扫描 Fenestra.toml 的 [[package.resources]] 块；缺失文件＝空表无错。
// error 非空＝语法/路径非法（调用方须终止构建）。
std::vector<PackageResource> parse_package_resources(const std::filesystem::path& toml_path,
                                                     std::string& error);

// 逐条拷贝到 app_dir/dest 并建中间目录；POSIX 对拷入文件置可执行位。
// 返回失败条数（0＝全部成功）。
int copy_package_resources(const std::filesystem::path& project,
                           const std::filesystem::path& app_dir,
                           const std::vector<PackageResource>& resources);

}  // namespace fns::cli
