// 子进程只读探测辅助（#10 WP-B）：捕获合并后的 stdout/stderr，不落盘不交互。
#pragma once

#include <string>

namespace fns::cli {

struct Captured {
    int code = 1;
    std::string output;
};

// command 已经过调用方的平台引号拼装；echo＝实时打印命令行（status 用），dry-run 探针传 false。
Captured run_capture(const std::string& command, bool echo);

// 直通执行（stdout/stderr 继承，构建/打包长任务用）。返回退出码。
int run_passthrough(const std::string& command);

// PATH 上是否存在可执行程序（fns-sign / gh 探测用，只读）。
bool tool_on_path(const std::string& program);

}  // namespace fns::cli
