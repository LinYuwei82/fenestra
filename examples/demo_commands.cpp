#include "demo_commands.h"

#include <cstdint>
#include <optional>
#include <string>

// 命令声明来自生成器输入头；这里只提供可编译的实现。
std::string greet(const std::string& name) { return "Hello, " + name; }

int add(int a, int b) { return a + b; }

std::int64_t uptime() { return 5000000000LL; }

DemoStatus status() {
    // 引号与 >2^32 数值是口径哨兵；last_error 缺省演示 null。
    return DemoStatus{"demo \"win\"", true, 5000000000LL, {8080, 9090}, std::nullopt};
}
