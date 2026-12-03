// phase 2 出码口径测试：struct 返回值聚合序列化 + 64 位带引号
// （docs/cmdgen-serialization.md）。解析/参数侧/注解等基础用例在 cmdgen_test.cpp。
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

#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            ++g_failures;                                                            \
        }                                                                            \
    } while (false)

bool has_issue(const std::vector<fns::cmdgen::TypeIssue>& issues, std::string_view location,
               std::string_view type) {
    for (const auto& issue : issues) {
        if (issue.location.find(location) != std::string::npos &&
            issue.type.find(type) != std::string::npos) {
            return true;
        }
    }
    return false;
}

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

bool contains(const std::string& text, std::string_view needle) {
    return text.find(needle) != std::string::npos;
}

constexpr const char* kPhase2 = R"SRC(
#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

struct Meta {
    std::string note;
    std::int64_t when = 0;
};

struct Report {
    std::string title;
    bool ok;
    int code;
    std::int64_t total;
    double ratio;
    std::optional<std::string> extra;
    std::vector<int> tags;
    Meta meta;
    std::map<std::string, int> counts;
};

FNS_COMMAND
Report build();

FNS_COMMAND
std::int64_t big();

FNS_COMMAND_ARGS(capability = "app.meta")
std::expected<Meta, fns::Error> meta_ok();
)SRC";

void test_phase2_struct_return() {
    auto module = parse_module(kPhase2);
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

    Emitter emitter(*module);
    const auto result = emitter.run();

    // helper 段与依赖 include 仅在存在 struct 返回值时注入。
    CHECK(contains(result.registry_cpp, "#include <charconv>"));
    CHECK(contains(result.registry_cpp, "\"fns/kernel/log.h\""));
    CHECK(contains(result.registry_cpp, "namespace detail {"));
    // 拓扑序：被引用的 Meta 先于 Report 出码。
    CHECK(contains(result.registry_cpp, "to_value(const Meta&"));
    CHECK(result.registry_cpp.find("inline fns::Value to_value(const Meta&") <
          result.registry_cpp.find("inline fns::Value to_value(const Report&"));
    // 字段表达式覆盖矩阵各分支。
    CHECK(contains(result.registry_cpp, "fns::gen::detail::j_text(v.title)"));
    CHECK(contains(result.registry_cpp, "fns::gen::detail::j_bool(v.ok)"));
    CHECK(contains(result.registry_cpp, "fns::gen::detail::j_int(v.code)"));
    CHECK(contains(result.registry_cpp, "fns::gen::detail::j_int(v.total)"));
    CHECK(contains(result.registry_cpp, "fns::gen::detail::j_real(v.ratio)"));
    CHECK(contains(result.registry_cpp,
                   "v.extra ? std::string(fns::gen::detail::j_text((*v.extra))) "
                   ": std::string(\"null\")"));
    CHECK(contains(result.registry_cpp,
                   "j_array(v.tags, [](const auto& fns_item) { return "
                   "fns::gen::detail::j_int(fns_item); })"));
    CHECK(contains(result.registry_cpp, "fns::gen::detail::to_value(v.meta).to_json()"));
    CHECK(contains(result.registry_cpp,
                   "j_object(v.counts, [](const auto& fns_key, const auto& fns_val) { "
                   "return fns::gen::detail::j_text(fns_key) + \":\" + "
                   "fns::gen::detail::j_int(fns_val); })"));
    // parse 防御回退到错误信封。
    CHECK(contains(result.registry_cpp, "聚合序列化失败: Report"));
    // expected<struct> 适配器走 to_value；int64 标量仍走 Value::from（运行时保引号）。
    CHECK(contains(result.registry_cpp, "return fns::gen::detail::to_value(*result);"));
    CHECK(contains(result.registry_cpp, "return fns::Value::from(::big());"));

    // TS：struct/int64 绑定显式 parse；接口字段口径 string|int64→string、optional→null。
    CHECK(contains(result.bindings_ts,
                   "export function build(signal?: AbortSignal): Promise<Report> {"));
    CHECK(contains(result.bindings_ts, ".then((text) => JSON.parse(text) as Report);"));
    CHECK(contains(result.bindings_ts,
                   "export function big(signal?: AbortSignal): Promise<string> {"));
    CHECK(contains(result.bindings_ts, ".then((text) => JSON.parse(text) as string);"));
    CHECK(contains(result.bindings_ts, ".then((text) => JSON.parse(text) as Meta);"));
    CHECK(contains(result.bindings_ts, "total: string;"));
    CHECK(contains(result.bindings_ts, "when?: string;"));
    CHECK(contains(result.bindings_ts, "extra: string | null;"));
    CHECK(contains(result.bindings_ts, "tags: number[];"));
    CHECK(contains(result.bindings_ts, "counts: Record<string, number>;"));
}

constexpr const char* kPhase2Reject = R"SRC(
#pragma once
#include <cstddef>
#include <map>
#include <memory>
#include <span>
#include <string>

struct BadField {
    std::shared_ptr<int> handle;
    long wide;
};

struct BadBlob {
    std::span<const std::byte> blob;
};

struct BadKey {
    std::map<int, std::string> kv;
};

FNS_COMMAND
BadField bad();

FNS_COMMAND
BadBlob blobbed();

FNS_COMMAND
BadKey keyed();
)SRC";

void test_phase2_matrix_rejects() {
    auto module = parse_module(kPhase2Reject);
    CHECK(module.has_value());
    if (!module) {
        return;
    }
    const auto issues = validate_module(*module);
    for (const auto& issue : issues) {
        std::fprintf(stderr, "issue: %s `%s`: %s\n", issue.location.c_str(), issue.type.c_str(),
                     issue.message.c_str());
    }
    // 通用循环负责不可映射/long；矩阵闭包只补 span（TS 可映射但无出码路径）与 map 键违例。
    CHECK(has_issue(issues, "结构体 'BadField' 字段 'handle'", "std::shared_ptr<int>"));
    CHECK(has_issue(issues, "结构体 'BadField' 字段 'wide'", "long"));
    CHECK(has_issue(issues, "结构体 'BadBlob' 字段 'blob'", "std::span"));
    CHECK(has_issue(issues, "结构体 'BadKey' 字段 'kv'", "std::map<int,std::string>"));
    CHECK(has_issue_msg(issues, "结构体 'BadKey' 字段 'kv'", "map 键仅支持 std::string"));
    CHECK(has_issue_msg(issues, "结构体 'BadBlob' 字段 'blob'", "无法聚合序列化"));
    // 同一违例不得双报：4 处违规各一次。
    CHECK(issues.size() == 4);
}

// struct 返回源在真实 generate/--check 管线里的产出与漂移检出。
void test_phase2_generate_check() {
    const auto dir = std::filesystem::temp_directory_path() / "fns-cmdgen-phase2-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto phase2 = dir / "phase2.h";
    {
        std::ofstream out(phase2);
        out << kPhase2;
    }
    const auto outdir = dir / "generated";
    CHECK(generate(phase2, outdir, false) == 0);
    CHECK(std::filesystem::exists(outdir / "command_registry.gen.cpp"));
    CHECK(std::filesystem::exists(outdir / "bindings.gen.ts"));
    CHECK(generate(phase2, outdir, true) == 0);
    // 源文件加命令后，--check 必须报漂移退出。
    {
        std::ofstream out(phase2);
        out << kPhase2 << "\nFNS_COMMAND\nbool extra_cmd();\n";
    }
    CHECK(generate(phase2, outdir, true) == 1);
    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    test_phase2_struct_return();
    test_phase2_matrix_rejects();
    test_phase2_generate_check();

    if (g_failures == 0) {
        std::printf("cmdgen_phase2_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "cmdgen_phase2_test: %d failure(s)\n", g_failures);
    return 1;
}
