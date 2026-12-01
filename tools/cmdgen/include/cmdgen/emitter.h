#pragma once

#include <string>

#include "cmdgen/ast.h"
#include "cmdgen/visitor.h"

namespace fns::cmdgen {

struct EmitResult {
    std::string registry_cpp;
    std::string bindings_ts;
};

// 把 AST 渲染为后端注册表与前端类型绑定。
class Emitter final : public AstVisitor {
public:
    explicit Emitter(const Module& module) : module_(module) {}

    EmitResult run();

    void visit_struct(const StructDecl& decl) override;
    void visit_command(const CommandDecl& decl) override;

private:
    const Module& module_;
    std::string structs_;
    std::string functions_;
    std::string adapters_;
    std::string table_;
};

}  // namespace fns::cmdgen
