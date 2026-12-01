// 插件独立进程宿主：握手、加载、命令转发、代理摘除与崩溃隔离。
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

#include "fns/kernel/command.h"
#include "fns/kernel/plugin_host.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::CommandRegistry;
using fns::kernel::ExecOn;
using fns::kernel::PluginHostOptions;
using fns::kernel::PluginHostProcess;

PluginHostOptions make_options(const char* host, const char* plugin) {
    PluginHostOptions options;
    options.executable = host;
    options.plugin = plugin;
    options.startup_timeout = std::chrono::milliseconds(5000);
    options.attach.command_timeout_ms = 5000;
    return options;
}

void test_normal_plugin(const char* host_exe, const char* plugin) {
    // 注册表必须比宿主对象活得久：宿主析构时要用它摘除代理命令。
    CommandRegistry commands;
    std::string error;
    auto host_process = PluginHostProcess::launch(make_options(host_exe, plugin), error);
    CHECK(host_process != nullptr);
    if (!host_process) {
        std::fprintf(stderr, "launch sample failed: %s\n", error.c_str());
        return;
    }
    CHECK(host_process->alive());
    CHECK(host_process->commands().size() == 3);
    CHECK(host_process->path() == std::filesystem::path(plugin));

    CHECK(host_process->attach(commands, error));
    // 重复附加被拒绝。
    CHECK(!host_process->attach(commands, error));

    const auto* echo = commands.find("plugin.echo");
    CHECK(echo != nullptr);
    CHECK(echo != nullptr && echo->exec_on == ExecOn::Worker);
    CHECK(echo != nullptr && echo->timeout_ms == 5000);
    CHECK(echo != nullptr && echo->capability == "plugin.echo");

    const auto result = commands.invoke("plugin.echo", "ignored");
    CHECK(result.has_value());
    CHECK(result.has_value() && *result == "plugin-ok");

    const auto late = commands.invoke("plugin.sleep", "");
    CHECK(late.has_value());
    CHECK(late.has_value() && *late == "plugin-late");

    // 不存在的命令不会落到宿主，注册表直接返回 NotFound。
    CHECK(!commands.invoke("plugin.missing", "").has_value());

    // 摘除后代理命令消失，再次调用不再有处理器。
    CHECK(host_process->detach());
    CHECK(!host_process->detach());
    CHECK(commands.find("plugin.echo") == nullptr);
    CHECK(!commands.invoke("plugin.echo", "").has_value());

    // 重新附加后析构自动摘除，不残留代理。
    error.clear();
    CHECK(host_process->attach(commands, error));
    CHECK(commands.find("plugin.echo") != nullptr);
    host_process.reset();
    CHECK(commands.find("plugin.echo") == nullptr);
}

void test_crash_isolation(const char* host_exe, const char* crash_plugin) {
    CommandRegistry commands;
    std::string error;
    auto host_process = PluginHostProcess::launch(make_options(host_exe, crash_plugin), error);
    CHECK(host_process != nullptr);
    if (!host_process) {
        std::fprintf(stderr, "launch crash plugin failed: %s\n", error.c_str());
        return;
    }

    CHECK(host_process->attach(commands, error));
    CHECK(commands.find("plugin.crash") != nullptr);

    // 插件 abort 结束宿主进程：主进程侧表现为命令失败，进程本身继续运行。
    const auto crashed = commands.invoke("plugin.crash", "");
    CHECK(!crashed.has_value());
    CHECK(!host_process->alive());

    // 宿主已退出，后续调用仍返回错误而不是崩溃或阻塞。
    const auto again = commands.invoke("plugin.crash", "");
    CHECK(!again.has_value());
    CHECK(commands.find("plugin.crash") != nullptr);

    CHECK(host_process->detach());
    CHECK(commands.find("plugin.crash") == nullptr);
}

void test_bad_capability(const char* host_exe, const char* bad_plugin) {
    std::string error;
    auto host_process = PluginHostProcess::launch(make_options(host_exe, bad_plugin), error);
    CHECK(host_process == nullptr);
    CHECK(error.find("capability") != std::string::npos);
}

void test_missing_paths(const char* host_exe) {
    std::string error;
    auto missing_plugin = PluginHostProcess::launch(
        make_options(host_exe, "definitely-missing-plugin.fnsplugin"), error);
    CHECK(missing_plugin == nullptr);
    CHECK(!error.empty());

    error.clear();
    PluginHostOptions options;
    options.executable = "definitely-missing-plugin-host";
    options.plugin = "whatever.fnsplugin";
    auto missing_host = PluginHostProcess::launch(options, error);
    CHECK(missing_host == nullptr);
    CHECK(!error.empty());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr,
                     "usage: plugin_host_test <host> <plugin> <crash-plugin> <bad-plugin>\n");
        return 2;
    }
    // 默认查找：宿主程序与测试可执行文件同目录。
    const auto discovered = fns::kernel::default_plugin_host_path(argv[0]);
    CHECK(!discovered.empty());
    CHECK(discovered.filename() == std::filesystem::path(argv[1]).filename());

    test_normal_plugin(argv[1], argv[2]);
    test_crash_isolation(argv[1], argv[3]);
    test_bad_capability(argv[1], argv[4]);
    test_missing_paths(argv[1]);

    std::printf("plugin_host_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
