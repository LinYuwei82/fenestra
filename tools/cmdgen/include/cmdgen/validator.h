#pragma once

#include <string>
#include <vector>

#include "cmdgen/ast.h"

namespace fns::cmdgen {

// 一条生成期类型诊断：位置 + 违规类型 + 修法，三者组成完整提示。
struct TypeIssue {
    std::string location;  // 如 "命令 'read_file' 返回值"
    std::string type;      // 原样写出的类型
    std::string message;   // 为什么不支持 + 怎么改
};

// 对照 fns::Value / Value::View / Codec 的实际支持面检查整个模块。
// 返回空表示可以安全生成；否则调用方必须放弃生成，不产出类型撒谎或无法编译的绑定。
std::vector<TypeIssue> validate_module(const Module& module);

}  // namespace fns::cmdgen
