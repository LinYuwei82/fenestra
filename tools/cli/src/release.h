// `fns release` 命令（#10 WP-B/WP-D）：--dry-run 计划表＋status 实况复查＋执行链（release_pipeline）。
#pragma once

#include <filesystem>

namespace fns::cli {

// argv[1]=="release" 转入；argc/argv 为完整参数（含命令名）。
int command_release(int argc, char** argv);

// status 实况复查（command_release 分发＋执行链尾阶段复用）。
int release_status(const std::filesystem::path& project);

}  // namespace fns::cli
