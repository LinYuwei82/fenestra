#pragma once

#include <filesystem>

namespace fns::cmdgen {

// 解析输入头文件并生成 command_registry.gen.cpp / bindings.gen.ts。
// check 为 true 时只比对现有文件是否最新；返回进程退出码（0 表示成功）。
int generate(const std::filesystem::path& input, const std::filesystem::path& outdir, bool check);

}  // namespace fns::cmdgen
