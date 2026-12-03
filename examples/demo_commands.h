// 生成器的 demo 输入：仅做文本解析；定义空宏后同一份头文件也能被 C++ 包含。
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#ifndef FNS_COMMAND
#define FNS_COMMAND
#endif

// phase 2 聚合序列化演示：struct 返回值 + 64 位带引号口径。
struct DemoStatus {
    std::string name;
    bool ready;
    std::int64_t uptime_ms;
    std::vector<int> ports;
    std::optional<std::string> last_error;
};

FNS_COMMAND
std::string greet(const std::string& name);

FNS_COMMAND
int add(int a, int b);

FNS_COMMAND
std::int64_t uptime();

FNS_COMMAND
DemoStatus status();
