#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "cmdgen/emitter.h"
#include "cmdgen/generator.h"
#include "cmdgen/parser.h"
#include "cmdgen/validator.h"

namespace {

using fns::cmdgen::Emitter;
using fns::cmdgen::generate;
using fns::cmdgen::parse_module;
using fns::cmdgen::validate_module;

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
    CHECK(result.registry_cpp.find(", true, false},") != std::string::npos);
    CHECK(result.registry_cpp.find("fns::Codec<ReadFileArgs>::from") != std::string::npos);

    CHECK(result.bindings_ts.find("export interface ReadFileArgs") != std::string::npos);
    CHECK(result.bindings_ts.find("import { invoke } from \"@fenestra-js/client\";") !=
          std::string::npos);
    CHECK(result.bindings_ts.find("export function greet(name: string, signal?: AbortSignal): "
                                   "Promise<string> {") != std::string::npos);
    CHECK(result.bindings_ts.find("invoke<string>(\"greet\", { name: name }, { signal })") !=
          std::string::npos);
    CHECK(result.bindings_ts.find(
              "export function readFile(args: ReadFileArgs, signal?: AbortSignal): "
              "Promise<string> {") != std::string::npos);
    CHECK(result.bindings_ts.find("invoke<string>(\"read_file\", { args: args }, { signal })") !=
          std::string::npos);
    CHECK(result.bindings_ts.find("export function windowSize(signal?: AbortSignal): Promise<number> {") !=
          std::string::npos);
    // 非 string 返回值：绑定层显式 parse（docs/cmdgen-serialization.md §3）。
    CHECK(result.bindings_ts.find(
              "invoke<string>(\"window_size\", undefined, { signal }).then((text) => "
              "JSON.parse(text) as number);") != std::string::npos);
}

// CommandContext 首参 + interactive 属性（issue #5）：上下文不进 payload/绑定，
// 适配器注入 current_command_context()；interactive 落到表与描述符。
constexpr const char* kContextSource = R"SRC(
#pragma once
#include <string>

FNS_COMMAND_ARGS(interactive = true, timeout_ms = 600000)
std::string pick_path(fns::kernel::CommandContext ctx, const std::string& kind);

FNS_COMMAND
bool touch(fns::kernel::CommandContext& ctx);
)SRC";

void test_context_and_interactive() {
    auto module = parse_module(kContextSource);
    CHECK(module.has_value());
    if (!module) {
        return;
    }

    CHECK(module->commands.size() == 2);
    const auto& pick = module->commands[0];
    CHECK(pick.params.size() == 2);
    CHECK(pick.params[0].is_context);
    CHECK(pick.params[1].name == "kind");
    CHECK(pick.attrs.interactive);
    CHECK(pick.attrs.timeout_ms == 600000);
    const auto& touch = module->commands[1];
    CHECK(touch.params.size() == 1 && touch.params[0].is_context);
    CHECK(!touch.attrs.interactive);

    // 上下文参数不得触发"参数只支持标量/结构体"告警。
    CHECK(validate_module(*module).empty());

    Emitter emitter(*module);
    const auto result = emitter.run();
    CHECK(result.registry_cpp.find("fns::kernel::current_command_context()") != std::string::npos);
    CHECK(result.registry_cpp.find("descriptor.interactive = entry.interactive;") !=
          std::string::npos);
    // 表行携带 interactive 标志。
    CHECK(result.registry_cpp.find("600000, false, false, true},") != std::string::npos);
    CHECK(result.registry_cpp.find("30000, false, false, false},") != std::string::npos);
    // ctx 不参与 args 解码。
    CHECK(result.registry_cpp.find("require<fns::kernel::CommandContext>") == std::string::npos);
    CHECK(result.registry_cpp.find("\"ctx\"") == std::string::npos);

    // TS 绑定只暴露真实参数，signal 恒在末位。
    CHECK(result.bindings_ts.find("export function pickPath(kind: string, signal?: AbortSignal): "
                                  "Promise<string> {") != std::string::npos);
    CHECK(result.bindings_ts.find("invoke<string>(\"pick_path\", { kind: kind }, { signal })") !=
          std::string::npos);
    CHECK(result.bindings_ts.find(
              "export function touch(signal?: AbortSignal): Promise<boolean> {") !=
          std::string::npos);
}

void test_new_diagnostics() {
    // 未知属性多半是拼写错误：生成期直接失败，不静默忽略。
    auto bad_attr = parse_module("FNS_COMMAND_ARGS(interactiv = true)\nstd::string f();");
    CHECK(!bad_attr.has_value());

    // CommandContext 只认首位参数。
    auto bad_position =
        parse_module("FNS_COMMAND\nstd::string g(std::string a, fns::kernel::CommandContext ctx);");
    CHECK(!bad_position.has_value());

    // interactive 取值必须为布尔字面量。
    auto bad_value = parse_module("FNS_COMMAND_ARGS(interactive = \"yes\")\nstd::string h();");
    CHECK(!bad_value.has_value());
}

void test_parse_error() {
    auto module = parse_module("FNS_COMMAND int broken(");
    CHECK(!module.has_value());
}

bool has_issue(const std::vector<fns::cmdgen::TypeIssue>& issues, std::string_view location,
               std::string_view type) {
    for (const auto& issue : issues) {
        if (issue.location.find(location) != std::string::npos && issue.type.find(type) !=
                                                                      std::string::npos) {
            return true;
        }
    }
    return false;
}

void test_validate_accepts_supported() {
    auto module = parse_module(kSource);
    CHECK(module.has_value());
    if (!module) {
        return;
    }
    const auto issues = validate_module(*module);
    for (const auto& issue : issues) {
        std::fprintf(stderr, "unexpected issue: %s `%s`: %s\n", issue.location.c_str(),
                     issue.type.c_str(), issue.message.c_str());
    }
    CHECK(issues.empty());
}

constexpr const char* kUnsupported = R"SRC(
#pragma once
#include <string>

FNS_COMMAND
void fire();

FNS_COMMAND
std::vector<int> list();

FNS_COMMAND
std::optional<std::string> maybe();

FNS_COMMAND
std::string take(std::string_view s);

FNS_COMMAND
std::string wide(std::int64_t n);

FNS_COMMAND
std::expected<std::string, std::string> wrong_err();

FNS_COMMAND
std::string unknown_struct(Untagged s);

FNS_COMMAND
long ambiguous();
)SRC";

bool has_issue_msg(const std::vector<fns::cmdgen::TypeIssue>& issues, std::string_view location,
                   std::string_view message_part) {
    for (const auto& issue : issues) {
        if (issue.location.find(location) != std::string::npos &&
            issue.message.find(message_part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

void test_validate_rejects_unsupported() {
    auto module = parse_module(kUnsupported);
    CHECK(module.has_value());
    if (!module) {
        return;
    }
    const auto issues = validate_module(*module);
    for (const auto& issue : issues) {
        std::fprintf(stderr, "issue: %s `%s`: %s\n", issue.location.c_str(), issue.type.c_str(),
                     issue.message.c_str());
    }
    CHECK(has_issue(issues, "命令 'fire'", "void"));
    CHECK(has_issue(issues, "命令 'list'", "std::vector<int>"));
    CHECK(has_issue(issues, "命令 'maybe'", "std::optional<std::string>"));
    CHECK(has_issue(issues, "参数 's'", "std::string_view"));
    CHECK(has_issue(issues, "参数 'n'", "std::int64_t"));
    CHECK(has_issue(issues, "命令 'wrong_err'", "std::string"));
    CHECK(has_issue(issues, "参数 's'", "Untagged"));
    CHECK(has_issue(issues, "命令 'ambiguous'", "long"));
    // phase 2 后的定向文案：顶层容器指向 struct 包装；long 指宽度问题；
    // 参数侧 64 位说明"返回值方向已支持、参数另行排期"。
    CHECK(has_issue_msg(issues, "命令 'list'", "包进本文件已声明的 struct"));
    CHECK(has_issue_msg(issues, "命令 'ambiguous'", "宽度随平台变化"));
    CHECK(has_issue_msg(issues, "参数 'n'", "返回值方向已支持"));
    // string_view 参数不受 phase 2 影响；8 处违规各报一次、均带修法。
    CHECK(issues.size() == 8);
    for (const auto& issue : issues) {
        CHECK(!issue.message.empty());
    }
}

// phase 2（struct 返回值聚合序列化 / 64 位带引号口径）用例拆至
// tests/cmdgen_phase2_test.cpp（受 500 行闸门约束）。

void test_generate_rejects_without_artifacts() {
    const auto dir = std::filesystem::temp_directory_path() / "fns-cmdgen-validate-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto input = dir / "commands.h";
    {
        std::ofstream out(input);
        out << kUnsupported;
    }
    const auto outdir = dir / "generated";

    const int rc = generate(input, outdir, false);
    CHECK(rc == 1);
    // 校验发生在建目录/写文件之前：无产物落盘。
    CHECK(!std::filesystem::exists(outdir / "command_registry.gen.cpp"));
    CHECK(!std::filesystem::exists(outdir / "bindings.gen.ts"));
    CHECK(!std::filesystem::exists(outdir));

    // 合法头文件应正常产出。
    const auto good = dir / "good.h";
    {
        std::ofstream out(good);
        out << kSource;
    }
    CHECK(generate(good, outdir, false) == 0);
    CHECK(std::filesystem::exists(outdir / "command_registry.gen.cpp"));
    CHECK(std::filesystem::exists(outdir / "bindings.gen.ts"));

    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    test_parse();
    test_emit();
    test_context_and_interactive();
    test_new_diagnostics();
    test_parse_error();
    test_validate_accepts_supported();
    test_validate_rejects_unsupported();
    test_generate_rejects_without_artifacts();

    if (g_failures == 0) {
        std::printf("cmdgen_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "cmdgen_test: %d failure(s)\n", g_failures);
    return 1;
}
