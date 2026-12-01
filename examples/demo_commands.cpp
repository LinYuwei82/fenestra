#include "demo_commands.h"

#include <string>

// greet 与 add 的声明来自生成器输入头；这里只提供可编译的实现。
std::string greet(const std::string& name) { return "Hello, " + name; }

int add(int a, int b) { return a + b; }
