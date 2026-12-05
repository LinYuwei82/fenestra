// `fns package` 命令（#10 WP-C，docs/catchup-release-chain.md §6）：
// 从 fns build 产物直出/转发产出发布资产（zip 直出、mac DMG 收编、AppImage
// 收编 linuxdeploy、nsis/msi/deb 走项目 CPack 开关转发）。
#pragma once

namespace fns::cli {

// argv[1]=="package" 转入；argc/argv 为完整参数（含命令名）。
int command_package(int argc, char** argv);

}  // namespace fns::cli
