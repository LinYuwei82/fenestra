#pragma once

#include <string>
#include <utility>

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
    // source_header 非空时，生成物会包含声明命令的输入头，便于与实现一起编译。
    explicit Emitter(const Module& module, std::string source_header = {})
        : module_(module), source_header_(std::move(source_header)) {}

    EmitResult run();

    void visit_struct(const StructDecl& decl) override;
    void visit_command(const CommandDecl& decl) override;

   private:
    const Module& module_;
    std::string source_header_;
    std::string structs_;
    std::string functions_;
    std::string adapters_;
    std::string table_;
};

}  // namespace fns::cmdgen
