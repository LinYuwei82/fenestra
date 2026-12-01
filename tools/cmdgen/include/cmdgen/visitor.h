#pragma once

#include "cmdgen/ast.h"

namespace fns::cmdgen {

// AST 访问者接口：新增输出形式只需实现新的 visitor。
class AstVisitor {
public:
    virtual ~AstVisitor() = default;
    virtual void visit_struct(const StructDecl& /*decl*/) {}
    virtual void visit_command(const CommandDecl& /*decl*/) {}
};

// 统一遍历顺序：先结构体，后命令。
void walk(const Module& module, AstVisitor& visitor);

}  // namespace fns::cmdgen
