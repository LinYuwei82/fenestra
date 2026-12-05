// shell 命令集·命令面与守卫测试（#9 WP1）：注册形状（数量/capability/Worker/
// serial/超时）＋模板匹配纯函数表驱动＋payload/白名单守卫电池＋空声明
// fail-closed。真进程用例（捕获/注入/超时杀/kill 三态）在 shell_exec_test.cpp。
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/shell_commands.h"
#include "shell_test_common.h"

namespace {

using shell_test::CommandDescriptor;
using shell_test::CommandRegistry;
using shell_test::ExecOn;
using shell_test::contains;
using shell_test::fill_stub_registry;
using fns::kernel::match_arg_template;
using fns::kernel::register_shell_commands;
using fns::kernel::ShellOptions;
using fns::kernel::Status;

void test_registration_surface() {
    CommandRegistry registry;
    ShellOptions options;
    options.programs = {shell_test::stub_program()};
    CHECK(register_shell_commands(registry, options) == 3);
    CHECK(registry.size() == 3);
    for (const char* name : {"shell.execute", "shell.spawn", "shell.kill"}) {
        const CommandDescriptor* descriptor = registry.find(name);
        CHECK(descriptor != nullptr);
        if (descriptor) {
            CHECK(descriptor->capability == name);  // 网关按同名能力校验。
            CHECK(descriptor->exec_on == ExecOn::Worker);
            CHECK(!descriptor->serial);  // 子进程相互独立（与 fs 的 serial=true 相反）。
        }
    }
    // execute 时限自持（D4），spawn/kill 执行器 5 s 兜底（设计稿 §3 表）。
    if (const CommandDescriptor* execute = registry.find("shell.execute")) {
        CHECK(execute->timeout_ms == 0);
    }
    if (const CommandDescriptor* spawn = registry.find("shell.spawn")) {
        CHECK(spawn->timeout_ms == 5000);
    }
    if (const CommandDescriptor* kill = registry.find("shell.kill")) {
        CHECK(kill->timeout_ms == 5000);
    }

    // 空声明＝注册仍发生但逐次 Forbidden（fail-closed；「不注册」由 Runtime
    // 装配层裁决）。
    CommandRegistry bare;
    CHECK(register_shell_commands(bare, ShellOptions{}) == 3);
    const auto denied = bare.invoke("shell.execute", "{\"program\":\"anything\",\"args\":[]}");
    CHECK(!denied.has_value());
    if (!denied) {
        CHECK(denied.error().code == Status::Forbidden);
        CHECK(contains(denied.error().detail, "不在白名单"));
    }
}

void test_match_arg_template() {
    CHECK(match_arg_template({}, {}));
    CHECK(!match_arg_template({"a"}, {}));
    CHECK(!match_arg_template({}, {"a"}));
    CHECK(match_arg_template({"--x", "{n}"}, {"--x", "anything"}));
    CHECK(!match_arg_template({"--x", "{n}"}, {"--y", "anything"}));
    CHECK(match_arg_template({"--x", "{a}", "{b}"}, {"--x", "", ""}));  // 占位接受空 token
    CHECK(!match_arg_template({"--x"}, {"--x", "--extra"}));            // 尾随参数拒绝
}

void test_payload_guards() {
    CommandRegistry registry;
    fill_stub_registry(registry);

    const auto bad_json = registry.invoke("shell.execute", "{");
    CHECK(!bad_json.has_value());
    if (!bad_json) {
        CHECK(bad_json.error().code == Status::InvalidArgument);
        CHECK(contains(bad_json.error().detail, "合法 JSON"));
    }

    const auto extra_field =
        registry.invoke("shell.execute", "{\"program\":\"stub\",\"args\":[],\"oops\":1}");
    CHECK(!extra_field.has_value());
    if (!extra_field) {
        CHECK(extra_field.error().code == Status::InvalidArgument);
        CHECK(contains(extra_field.error().detail, "oops"));
    }

    const auto missing_program = registry.invoke("shell.execute", "{\"args\":[]}");
    CHECK(!missing_program.has_value());
    if (!missing_program) {
        CHECK(contains(missing_program.error().detail, "program"));
    }

    const auto args_not_array =
        registry.invoke("shell.execute", "{\"program\":\"stub\",\"args\":\"x\"}");
    CHECK(!args_not_array.has_value());
    if (!args_not_array) {
        CHECK(contains(args_not_array.error().detail, "字符串数组"));
    }

    // timeout_ms：0/负数/超上限/非整数全部 InvalidArgument（1..600000）。
    for (const char* bad : {"0", "-1", "600001", "\"1000\"", "1.5"}) {
        const auto rejected = registry.invoke(
            "shell.execute",
            std::string("{\"program\":\"stub\",\"args\":[\"echo\",\"x\"],\"timeout_ms\":") + bad +
                "}");
        CHECK(!rejected.has_value());
        if (!rejected) {
            CHECK(rejected.error().code == Status::InvalidArgument);
        }
    }

    const auto unknown_program =
        registry.invoke("shell.execute", "{\"program\":\"rm\",\"args\":[]}");
    CHECK(!unknown_program.has_value());
    if (!unknown_program) {
        CHECK(unknown_program.error().code == Status::Forbidden);
        CHECK(contains(unknown_program.error().detail, "[[shell.allowed]]"));
    }

    const auto template_mismatch = registry.invoke(
        "shell.execute",
        "{\"program\":\"twoparts\",\"args\":[\"--fns-shell-stub\",\"echo\",\"extra\"]}");
    CHECK(!template_mismatch.has_value());
    if (!template_mismatch) {
        CHECK(template_mismatch.error().code == Status::Forbidden);
        CHECK(contains(template_mismatch.error().detail, "不匹配模板"));
    }

    // 字面段逐字相等：桩模板首段被篡改同样整体拒绝。
    const auto literal_mismatch = registry.invoke(
        "shell.execute", "{\"program\":\"stub\",\"args\":[\"--wrong\",\"echo\",\"x\"]}");
    CHECK(!literal_mismatch.has_value());
    if (!literal_mismatch) {
        CHECK(literal_mismatch.error().code == Status::Forbidden);
    }

    // kill：只接受 {"pid":N}，字符串/负数/未知字段都拒。
    for (const char* bad : {R"({"pid":"7"})", R"({"pid":-1})", R"({"pid":7,"x":1})", "{}"}) {
        const auto rejected = registry.invoke("shell.kill", bad);
        CHECK(!rejected.has_value());
        if (!rejected) {
            CHECK(rejected.error().code == Status::InvalidArgument);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (!shell_test::bootstrap(argc, argv, "shell_commands_test")) {
        return 1;
    }
    test_registration_surface();
    test_match_arg_template();
    test_payload_guards();
    return shell_test::report("shell_commands_test");
}
