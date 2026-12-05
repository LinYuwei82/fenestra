// `fns release` 命令（#10 WP-B）：--dry-run 计划表＋status 实况复查。
// 执行链（build→package→sign→upload）在 WP-D 接线（docs/catchup-release-chain.md §9）。
#pragma once

#include <filesystem>

namespace fns::cli {

// argv[1]=="release" 转入；argc/argv 为完整参数（含命令名）。
int command_release(int argc, char** argv);

}  // namespace fns::cli
