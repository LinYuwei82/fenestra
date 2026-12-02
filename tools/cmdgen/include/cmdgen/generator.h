#pragma once

#include <filesystem>

namespace fns::cmdgen {

// 解析输入头文件并生成 command_registry.gen.cpp / bindings.gen.ts。
// bindings_outdir 为空时与 outdir 相同；非空时把 TypeScript 绑定放到该目录，
// 便于直接生成到 frontend 内供模块解析。
// check 为 true 时只比对现有文件是否最新；返回进程退出码（0 表示成功）。
int generate(const std::filesystem::path& input, const std::filesystem::path& outdir, bool check,
             const std::filesystem::path& bindings_outdir = {});

}  // namespace fns::cmdgen
