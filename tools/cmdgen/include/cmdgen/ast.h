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
    // 默认异步：未显式声明 thread 时交给工作线程执行。
    std::string thread = "worker";
    int timeout_ms = 30000;
    // 允许在 IPC/UI 线程同步执行；仅对 worker 线程生效，默认关闭。
    bool sync_ok = false;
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
