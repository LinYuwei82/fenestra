// 生成器的 demo 输入：仅做文本解析；定义空宏后同一份头文件也能被 C++ 包含。
#pragma once
#include <string>

#ifndef FNS_COMMAND
#define FNS_COMMAND
#endif

FNS_COMMAND
std::string greet(const std::string& name);

FNS_COMMAND
int add(int a, int b);
