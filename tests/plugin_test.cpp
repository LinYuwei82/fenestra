// 扩展机制：动态库加载、ABI 校验、capability 强制、命令摘除与 Worker 超时。
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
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

using namespace std::chrono_literals;

class OutcomeLog {
   public:
    bool wait_for(std::size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return outcomes_.size() >= count; });
    }
    std::size_t count() {
        std::lock_guard lock(mutex_);
        return outcomes_.size();
    }
    void push(fns::kernel::CommandState state) {
        {
            std::lock_guard lock(mutex_);
            outcomes_.push_back(state);
        }
        cv_.notify_all();
    }

   private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<fns::kernel::CommandState> outcomes_;
};

}  // namespace

int main(int argc, char** argv) {
    using fns::kernel::CommandExecutor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::CommandState;
    using fns::kernel::ExecOn;
    using fns::kernel::Plugin;

    if (argc < 3) {
        std::fprintf(stderr, "usage: plugin_test <plugin> <bad-capability-plugin>\n");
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

    Plugin::AttachOptions options;
    options.command_timeout_ms = 30;
    CHECK(plugin->attach(commands, error, options));
    CHECK(plugin->attached());
    // 重复注册被拒绝。
    CHECK(!plugin->attach(commands, error));

    // 插件命令必须是 Worker 且带 capability，超时来自 AttachOptions。
    const auto* echo = commands.find("plugin.echo");
    CHECK(echo != nullptr);
    CHECK(echo != nullptr && echo->exec_on == ExecOn::Worker);
    CHECK(echo != nullptr && echo->timeout_ms == 30);
    CHECK(echo != nullptr && echo->capability == "plugin.echo");

    const auto result = commands.invoke("plugin.echo", "ignored");
    CHECK(result.has_value());
    CHECK(result.has_value() && *result == "plugin-ok");

    // 真实超时：慢插件命令在超时后标记 TimedOut，晚到结果不再回调。
    const auto* slow = commands.find("plugin.sleep");
    CHECK(slow != nullptr && slow->exec_on == ExecOn::Worker);
    if (slow != nullptr) {
        CommandExecutor executor(2);
        OutcomeLog log;
        auto handler = slow->handler;
        executor.submit(
            7, slow->name, [handler](std::stop_token) -> fns::kernel::CommandResult { return handler(""); },
            slow->timeout_ms, slow->serial,
            [&](std::uint32_t, CommandState state, std::string_view) { log.push(state); });
        CHECK(log.wait_for(1, 1000ms));
        std::this_thread::sleep_for(220ms);
        CHECK(log.count() == 1);
        CHECK(executor.state(7) == std::nullopt);
        executor.stop();
    }

    // 卸载前摘除命令：detach 后注册表不再有该命令。
    CHECK(plugin->detach());
    CHECK(!plugin->attached());
    CHECK(commands.find("plugin.echo") == nullptr);
    CHECK(!commands.invoke("plugin.echo", "").has_value());
    CHECK(!plugin->detach());

    // 再次附加后析构，自动摘除，不留悬空处理器。
    error.clear();
    CHECK(plugin->attach(commands, error));
    CHECK(commands.find("plugin.echo") != nullptr);
    plugin.reset();
    CHECK(commands.find("plugin.echo") == nullptr);

    // 空 capability 插件必须被拒绝，且不残留命令。
    error.clear();
    auto bad = Plugin::open(argv[2], error);
    CHECK(bad != nullptr);
    if (bad) {
        error.clear();
        CHECK(!bad->attach(commands, error));
        CHECK(error.find("capability") != std::string::npos);
        CHECK(commands.find("plugin.open") == nullptr);
        bad.reset();
    }

    // 不存在的库路径返回空指针并填充错误。
    error.clear();
    const auto missing = Plugin::open("definitely-missing-plugin.fnsplugin", error);
    CHECK(missing == nullptr);
    CHECK(!error.empty());

    std::printf("plugin_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
