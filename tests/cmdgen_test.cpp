#include <cstdio>
#include <string>

#include "cmdgen/emitter.h"
#include "cmdgen/parser.h"

namespace {

using fns::cmdgen::Emitter;
using fns::cmdgen::parse_module;

int g_failures = 0;

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                     \
        }                                                                     \
    } while (false)

constexpr const char* kSource = R"SRC(
#pragma once
#include <string>

struct ReadFileArgs {
    std::string path;
    bool binary = false;
};

FNS_COMMAND
std::string greet(const std::string& name);

FNS_COMMAND_ARGS(thread = "worker", capability = "fs.read", timeout_ms = 5000)
std::expected<std::string, fns::Error> read_file(const ReadFileArgs& args);

FNS_COMMAND_ARGS(sync_ok = true)
int window_size();
)SRC";

void test_parse() {
    auto module = parse_module(kSource);
    CHECK(module.has_value());
    if (!module) {
        return;
    }

    CHECK(module->structs.size() == 1);
    CHECK(module->commands.size() == 3);
    if (module->structs.size() == 1) {
        CHECK(module->structs[0].name == "ReadFileArgs");
        CHECK(module->structs[0].fields.size() == 2);
        CHECK(module->structs[0].fields[0].type == "std::string");
        CHECK(module->structs[0].fields[0].name == "path");
        CHECK(module->structs[0].fields[1].has_default);
    }

    if (module->commands.size() == 3) {
        const auto& greet = module->commands[0];
        CHECK(greet.name == "greet");
        CHECK(greet.return_type == "std::string");
        CHECK(greet.params.size() == 1);
        CHECK(greet.params[0].type == "const std::string&");
        CHECK(greet.params[0].name == "name");
        // 未声明 thread 时默认异步（worker），sync_ok 默认关闭。
        CHECK(greet.attrs.thread == "worker");
        CHECK(!greet.attrs.sync_ok);
        CHECK(greet.attrs.timeout_ms == 30000);

        const auto& read_file = module->commands[1];
        CHECK(read_file.name == "read_file");
        CHECK(read_file.params.size() == 1);
        CHECK(read_file.params[0].type == "const ReadFileArgs&");
        CHECK(read_file.attrs.thread == "worker");
        CHECK(read_file.attrs.capability == "fs.read");
        CHECK(read_file.attrs.timeout_ms == 5000);

        const auto& window_size = module->commands[2];
        CHECK(window_size.name == "window_size");
        CHECK(window_size.attrs.thread == "worker");
        CHECK(window_size.attrs.sync_ok);
    }
}

void test_emit() {
    auto module = parse_module(kSource);
    CHECK(module.has_value());
    if (!module) {
        return;
    }

    Emitter emitter(*module);
    const auto result = emitter.run();

    CHECK(result.registry_cpp.find("fn_greet") != std::string::npos);
    CHECK(result.registry_cpp.find("\"fs.read\"") != std::string::npos);
    CHECK(result.registry_cpp.find("fns::ExecOn::Worker") != std::string::npos);
    CHECK(result.registry_cpp.find("descriptor.sync_ok = entry.sync_ok;") != std::string::npos);
    CHECK(result.registry_cpp.find(", true},") != std::string::npos);
    CHECK(result.registry_cpp.find("fns::Codec<ReadFileArgs>::from") != std::string::npos);

    CHECK(result.bindings_ts.find("export interface ReadFileArgs") != std::string::npos);
    CHECK(result.bindings_ts.find("import { invoke } from \"@fenestra-js/client\";") !=
          std::string::npos);
    CHECK(result.bindings_ts.find("export function greet(name: string): Promise<string> {") !=
          std::string::npos);
    CHECK(result.bindings_ts.find("invoke<string>(\"greet\", { name: name })") !=
          std::string::npos);
    CHECK(result.bindings_ts.find(
              "export function readFile(args: ReadFileArgs): Promise<string> {") !=
          std::string::npos);
    CHECK(result.bindings_ts.find("invoke<string>(\"read_file\", { args: args })") !=
          std::string::npos);
    CHECK(result.bindings_ts.find("export function windowSize(): Promise<number> {") !=
          std::string::npos);
}

void test_parse_error() {
    auto module = parse_module("FNS_COMMAND int broken(");
    CHECK(!module.has_value());
}

}  // namespace

int main() {
    test_parse();
    test_emit();
    test_parse_error();

    if (g_failures == 0) {
        std::printf("cmdgen_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "cmdgen_test: %d failure(s)\n", g_failures);
    return 1;
}
