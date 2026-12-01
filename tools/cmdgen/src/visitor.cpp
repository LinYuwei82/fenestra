#include "cmdgen/visitor.h"

namespace fns::cmdgen {

void walk(const Module& module, AstVisitor& visitor) {
    for (const StructDecl& decl : module.structs) {
        visitor.visit_struct(decl);
    }
    for (const CommandDecl& decl : module.commands) {
        visitor.visit_command(decl);
    }
}

}  // namespace fns::cmdgen
