// 扩展机制：动态库加载、ABI 版本校验与命令注册。
#include <cstdio>
#include <filesystem>
#include <string>

#include "fns/kernel/command.h"
#include "fns/kernel/plugin.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

}  // namespace

int main(int argc, char** argv) {
    using fns::kernel::CommandRegistry;
    using fns::kernel::Plugin;

    if (argc < 2) {
        std::fprintf(stderr, "usage: plugin_test <path-to-plugin>\n");
        return 2;
    }

    CommandRegistry commands;
    std::string error;
    auto plugin = Plugin::open(argv[1], error);
    CHECK(plugin != nullptr);
    if (!plugin) {
        std::fprintf(stderr, "open failed: %s\n", error.c_str());
        return 1;
    }
    CHECK(plugin->path() == std::filesystem::path(argv[1]));
    CHECK(!plugin->attached());

    CHECK(plugin->attach(commands, error));
    CHECK(plugin->attached());
    // 重复注册被拒绝。
    CHECK(!plugin->attach(commands, error));

    CHECK(commands.find("plugin.echo") != nullptr);
    const auto result = commands.invoke("plugin.echo", "ignored");
    CHECK(result.has_value());
    CHECK(result.has_value() && *result == "plugin-ok");

    // 不存在的库路径返回空指针并填充错误。
    error.clear();
    const auto missing = Plugin::open("definitely-missing-plugin.fnsplugin", error);
    CHECK(missing == nullptr);
    CHECK(!error.empty());

    std::printf("plugin_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
