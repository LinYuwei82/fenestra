// shell 命令集·真进程执行测试（#9 WP1）：stdout/stderr 捕获与退出码、输出
// 截断、注入样例逐字节回环（空格/中文/引号/反斜杠/元字符＝参数不经 shell
// 解释器，§2 D2）、超时主动杀且无孤儿（§2 D4）、spawn/kill 注册表三态
// （killed / already-exited / not-managed）。命令面与 payload 守卫在
// shell_commands_test.cpp。
#include <chrono>
#include <string>
#include <vector>

#include "shell_test_common.h"

namespace {

using shell_test::CommandRegistry;
using shell_test::contains;
using shell_test::fill_stub_registry;
using shell_test::json_number_after;
using shell_test::payload;
using shell_test::process_alive;
using shell_test::stub_program;
using fns::kernel::json_escape;
using fns::kernel::register_shell_commands;
using fns::kernel::ShellOptions;

void test_execute_capture() {
    CommandRegistry registry;
    fill_stub_registry(registry);

    const auto echoed = registry.invoke("shell.execute", payload({"echo", "hello world"}));
    CHECK(echoed.has_value());
    if (echoed) {
        CHECK(contains(*echoed, "\"exit_code\":0"));
        CHECK(contains(*echoed, "\"stdout\":\"hello world\\n\"") ||
              contains(*echoed, "\"stdout\":\"hello world\\r\\n\""));
        CHECK(contains(*echoed, "\"timed_out\":false"));
    }

    const auto failed = registry.invoke("shell.execute", payload({"stderr3", "boom"}));
    CHECK(failed.has_value());
    if (failed) {
        CHECK(contains(*failed, "\"exit_code\":3"));
        CHECK(contains(*failed, "\"stderr\":\"boom\""));
    }

    // 截断：上限 1 KiB，产 5 KiB＝stdout 恰 1024 'A' 且 truncated 标志。
    CommandRegistry capped;
    ShellOptions options;
    options.max_output_bytes = 1024;
    options.programs = {stub_program()};
    (void)register_shell_commands(capped, options);
    const auto chatter = capped.invoke("shell.execute", payload({"chatter", "5000"}));
    CHECK(chatter.has_value());
    if (chatter) {
        CHECK(contains(*chatter, "\"stdout_truncated\":true"));
        CHECK(contains(*chatter, std::string(1024, 'A')));
        CHECK(!contains(*chatter, std::string(1025, 'A')));
    }
}

void test_execute_injection_samples() {
    CommandRegistry registry;
    fill_stub_registry(registry);
    const std::vector<std::string> samples = {
        "a b  c",
        "\xe4\xb8\xad\xe6\x96\x87\xe5\x8f\x82\xe6\x95\xb0",  // 中文参数
        "quote\"and\\slash",                                  // " 与 \ 混合
        "trail\\",                                            // 尾反斜杠（MSVCRT 翻倍面）
        "x & y | z ; echo > f.txt `id` $(id)",                // POSIX/NT 元字符当字面量
        "-rf --flag=value",                                   // 前导破折号原样进 argv
    };
    for (const std::string& sample : samples) {
        const auto result = registry.invoke("shell.execute", payload({"echo", sample}));
        CHECK(result.has_value());
        if (result) {
            // 反解析 stdout 字段：json_escape 后应含 sample 的转义形（逐字节回环）。
            CHECK(contains(*result, "\"" + json_escape(sample) + "\\n\"") ||
                  contains(*result, "\"" + json_escape(sample) + "\\r\\n\""));
            CHECK(contains(*result, "\"exit_code\":0"));
        }
    }
}

void test_execute_timeout_no_orphan() {
    CommandRegistry registry;
    fill_stub_registry(registry);
    const auto started = std::chrono::steady_clock::now();
    const auto result = registry.invoke(
        "shell.execute",
        "{\"program\":\"stub\",\"args\":[\"--fns-shell-stub\",\"pidsleep\",\"\"] ,"
        "\"timeout_ms\":500}");
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - started)
                             .count();
    CHECK(result.has_value());
    CHECK(elapsed >= 400 && elapsed < 5000);
    if (!result) {
        return;
    }
    CHECK(contains(*result, "\"timed_out\":true"));
    // 桩自报 pid（stdout 行）＝返回时该进程必须已死（无孤儿，§2 D4）。
    const unsigned long long pid = json_number_after(*result, "\"stdout\":\"");
    CHECK(pid != 0);
    if (pid != 0) {
        CHECK(!process_alive(pid));
    }
}

void test_spawn_kill_states() {
    CommandRegistry registry;
    fill_stub_registry(registry);

    // 表外 pid＝not-managed，无副作用。
    const auto stray = registry.invoke("shell.kill", "{\"pid\":4000000000}");
    CHECK(stray.has_value());
    if (stray) {
        CHECK(contains(*stray, "\"state\":\"not-managed\""));
    }

    // spawn 常驻桩→kill＝killed 且进程确实死亡。
    const auto spawned = registry.invoke(
        "shell.spawn", "{\"program\":\"stub\",\"args\":[\"--fns-shell-stub\",\"pidsleep\",\"x\"]}");
    CHECK(spawned.has_value());
    if (!spawned) {
        return;
    }
    const unsigned long long pid = json_number_after(*spawned, "\"pid\":");
    CHECK(pid != 0);
    const auto killed = registry.invoke("shell.kill", "{\"pid\":" + std::to_string(pid) + "}");
    CHECK(killed.has_value());
    if (killed) {
        CHECK(contains(*killed, "\"state\":\"killed\"") ||
              contains(*killed, "\"state\":\"already-exited\""));
    }
    for (int waited = 0; waited < 30 && process_alive(pid); ++waited) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    CHECK(!process_alive(pid));

    // 二次 kill＝not-managed（表已移除）。
    const auto again = registry.invoke("shell.kill", "{\"pid\":" + std::to_string(pid) + "}");
    CHECK(again.has_value());
    if (again) {
        CHECK(contains(*again, "\"state\":\"not-managed\""));
    }

    // spawn 即退桩→等 1.2 s 后 kill＝already-exited。
    const auto quick = registry.invoke(
        "shell.spawn", "{\"program\":\"stub\",\"args\":[\"--fns-shell-stub\",\"quick\",\"\"]}");
    CHECK(quick.has_value());
    if (quick) {
        const unsigned long long qpid = json_number_after(*quick, "\"pid\":");
        CHECK(qpid != 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        const auto reaped = registry.invoke("shell.kill", "{\"pid\":" + std::to_string(qpid) + "}");
        CHECK(reaped.has_value());
        if (reaped) {
            CHECK(contains(*reaped, "\"state\":\"already-exited\""));
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (!shell_test::bootstrap(argc, argv, "shell_exec_test")) {
        return 1;
    }
    test_execute_capture();
    test_execute_injection_samples();
    test_execute_timeout_no_orphan();
    test_spawn_kill_states();
    return shell_test::report("shell_exec_test");
}
