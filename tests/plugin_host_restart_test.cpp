// 插件宿主阶段二：命令超时、崩溃后重建与连续崩溃降级。
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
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

using namespace std::chrono_literals;
using fns::kernel::CommandExecutor;
using fns::kernel::CommandRegistry;
using fns::kernel::CommandState;
using fns::kernel::PluginHostOptions;
using fns::kernel::PluginHostProcess;

class OutcomeLog {
   public:
    bool wait_for(std::size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return outcomes_.size() >= count; });
    }
    void push(CommandState state) {
        {
            std::lock_guard lock(mutex_);
            outcomes_.push_back(state);
        }
        cv_.notify_all();
    }
    CommandState last() {
        std::lock_guard lock(mutex_);
        return outcomes_.empty() ? CommandState::Pending : outcomes_.back();
    }

   private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<CommandState> outcomes_;
};

PluginHostOptions make_options(const char* host, const char* plugin, int timeout_ms,
                               int max_restarts) {
    PluginHostOptions options;
    options.executable = host;
    options.plugin = plugin;
    options.startup_timeout = 5000ms;
    options.attach.command_timeout_ms = timeout_ms;
    options.max_restarts = max_restarts;
    return options;
}

int current_pid() {
#if defined(_WIN32)
    return _getpid();
#else
    return getpid();
#endif
}

void set_marker_env(const std::string& value) {
#if defined(_WIN32)
    (void)_putenv_s("FNS_PLUGIN_CRASH_MARKER", value.c_str());
#else
    (void)setenv("FNS_PLUGIN_CRASH_MARKER", value.c_str(), 1);
#endif
}

void clear_marker_env() {
#if defined(_WIN32)
    (void)_putenv_s("FNS_PLUGIN_CRASH_MARKER", "");
#else
    (void)unsetenv("FNS_PLUGIN_CRASH_MARKER");
#endif
}

// 主进程侧超时：CommandExecutor 按时标记 TimedOut，宿主仍能并行服务其他命令。
void test_timeout(const char* host_exe, const char* sample) {
    // 注册表必须比宿主对象活得久：宿主析构时要用它摘除代理命令。
    CommandRegistry commands;
    std::string error;
    // 宿主侧 500ms、主进程执行器 30ms：确保由主进程先判定超时，避免两端同时到期。
    auto host = PluginHostProcess::launch(make_options(host_exe, sample, 500, 1), error);
    CHECK(host != nullptr);
    if (!host) {
        std::fprintf(stderr, "launch sample failed: %s\n", error.c_str());
        return;
    }
    CHECK(host->attach(commands, error));

    CommandExecutor executor(2);
    OutcomeLog log;
    executor.submit(
        1, "plugin.slow", [&commands](std::stop_token) { return commands.invoke("plugin.slow", ""); }, 30,
        false,
        [&log](std::uint32_t, CommandState state, std::string_view) { log.push(state); });
    CHECK(log.wait_for(1, 2000ms));
    CHECK(log.last() == CommandState::TimedOut);

    // 慢命令仍占用宿主工作线程时，其他命令不受影响。
    const auto echo = commands.invoke("plugin.echo", "");
    CHECK(echo.has_value() && *echo == "plugin-ok");

    // 宿主侧 500ms 后回包（主进程已超时丢弃），代理等待线程随之释放。
    std::this_thread::sleep_for(1600ms);
    const auto again = commands.invoke("plugin.echo", "");
    CHECK(again.has_value() && *again == "plugin-ok");
    executor.stop();
    CHECK(host->alive());
}

// 崩溃后首次调用触发重建：新宿主重新加载插件并可继续服务。
void test_restart(const char* host_exe, const char* crash_once) {
    const auto marker = std::filesystem::temp_directory_path() /
                        ("fns-plugin-restart-" + std::to_string(current_pid()));
    std::filesystem::remove(marker);
    set_marker_env(marker.string());

    CommandRegistry commands;
    std::string error;
    auto host = PluginHostProcess::launch(make_options(host_exe, crash_once, 5000, 1), error);
    CHECK(host != nullptr);
    if (!host) {
        std::fprintf(stderr, "launch crash-once failed: %s\n", error.c_str());
        clear_marker_env();
        return;
    }
    CHECK(host->attach(commands, error));

    CHECK(!commands.invoke("plugin.crash", "").has_value());
    CHECK(!host->alive());
    CHECK(!host->degraded());

    // 下一次调用拉起新宿主；插件读到标记文件后不再崩溃。
    const auto recovered = commands.invoke("plugin.echo", "");
    CHECK(recovered.has_value() && *recovered == "recovered");
    CHECK(host->alive());
    CHECK(host->restart_count() == 1);
    CHECK(!host->degraded());

    // 重建后的插件实例同样不应再崩溃。
    const auto second = commands.invoke("plugin.crash", "");
    CHECK(second.has_value() && *second == "recovered");

    std::filesystem::remove(marker);
    clear_marker_env();
}

// 连续崩溃超过上限后降级：后续调用快速失败，不再尝试重建。
void test_degrade(const char* host_exe, const char* crash_always) {
    CommandRegistry commands;
    std::string error;
    auto host = PluginHostProcess::launch(make_options(host_exe, crash_always, 5000, 1), error);
    CHECK(host != nullptr);
    if (!host) {
        std::fprintf(stderr, "launch crash-always failed: %s\n", error.c_str());
        return;
    }
    CHECK(host->attach(commands, error));

    CHECK(!commands.invoke("plugin.crash", "").has_value());
    CHECK(!host->alive());

    CHECK(!commands.invoke("plugin.crash", "").has_value());
    CHECK(host->restart_count() == 1);
    CHECK(!host->degraded());

    CHECK(!commands.invoke("plugin.crash", "").has_value());
    CHECK(host->degraded());
    CHECK(!host->alive());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(
            stderr,
            "usage: plugin_host_restart_test <host> <crash-once> <crash-always> <sample>\n");
        return 2;
    }
    test_timeout(argv[1], argv[4]);
    test_restart(argv[1], argv[2]);
    test_degrade(argv[1], argv[3]);

    std::printf("plugin_host_restart_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
