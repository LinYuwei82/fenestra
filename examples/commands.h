// 生成器的示例输入：只做文本解析，不参与编译。
#pragma once
#include <string>

struct ReadFileArgs {
    std::string path;
    bool binary = false;
};

FNS_COMMAND
std::string greet(const std::string& name);

FNS_COMMAND_ARGS(thread = "worker", capability = "fs.read", timeout_ms = 5000)
std::expected<std::string, fns::Error> read_file(const ReadFileArgs& args);
