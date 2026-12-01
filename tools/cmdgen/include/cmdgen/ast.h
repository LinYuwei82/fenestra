#pragma once

#include <string>
#include <vector>

namespace fns::cmdgen {

struct Param {
    std::string type;
    std::string name;
};

struct Field {
    std::string type;
    std::string name;
    bool has_default = false;
    std::string default_value;
};

struct StructDecl {
    std::string name;
    std::vector<Field> fields;
};

struct Attributes {
    std::string capability;
    std::string thread = "main";
    int timeout_ms = 30000;
};

struct CommandDecl {
    std::string name;
    std::string return_type;
    std::vector<Param> params;
    Attributes attrs;
};

struct Module {
    std::vector<StructDecl> structs;
    std::vector<CommandDecl> commands;
};

}  // namespace fns::cmdgen
