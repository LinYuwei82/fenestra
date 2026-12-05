#pragma once

#include <filesystem>
#include <string>

namespace fns::cli {

// 打印错误并累计失败次数；命令随后仍返回各自的退出码。
void fail(const std::string& message);

// 从目标目录推导合法项目名（init/build/package 共用口径，非法字符→下划线）。
std::string project_name_from_dir(const std::filesystem::path& dir);

// Q1 裁决（#10）：当前平台能否产出该 target。不支持＝标灰跳过，不报错。
bool target_supported_here(const std::string& target);

// 读环境变量（未设/空＝返回空串）。MSVC 走 _dupenv_s 避 C4996（kernel log.cpp 同判例）。
std::string get_env(const char* name);

}  // namespace fns::cli
