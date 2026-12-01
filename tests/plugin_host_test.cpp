// 插件独立进程宿主：握手、加载、命令转发、代理摘除、签名策略与崩溃隔离。
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <thread>

#include "fns/kernel/command.h"
#include "fns/kernel/plugin_host.h"
#include "fns/updater/signature.h"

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
using fns::kernel::PluginSignaturePolicy;

// RFC 8032 测试私钥（seed || public key）与对应公钥，仅用于测试验签链路。
constexpr std::string_view kSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
constexpr std::string_view kPublicHex =
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";

std::string sign_file_hex(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto bytes = std::span<const std::byte>(
        reinterpret_cast<const std::byte*>(text.data()), text.size());
    const auto key = fns::updater::decode_hex(kSecretHex);
    const auto signature = fns::updater::sign_ed25519(bytes, *key);
    return fns::updater::encode_hex(*signature);
}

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

void test_signature_policy(const char* host_exe, const char* plugin) {
    // 复制到临时目录，避免与其他测试共享构建产物上的签名文件。
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "fenestra-plugin-host-signature-test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    const std::filesystem::path copy = root / std::filesystem::path(plugin).filename();
    std::filesystem::copy_file(plugin, copy, std::filesystem::copy_options::overwrite_existing,
                               ec);
    CHECK(!ec);
    const std::filesystem::path signature(copy.string() + ".sig");

    auto options = make_options(host_exe, copy.string().c_str());
    options.signature.policy = PluginSignaturePolicy::Require;
    options.signature.public_key_hex = std::string(kPublicHex);

    // Require 策略下未签名插件被宿主拒绝，主进程只看到错误。
    std::string error;
    auto rejected = PluginHostProcess::launch(options, error);
    CHECK(rejected == nullptr);
    CHECK(error.find("signature") != std::string::npos);

    // 附上合法签名后可在同一策略下加载并转发命令。
    {
        std::ofstream out(signature, std::ios::binary | std::ios::trunc);
        out << sign_file_hex(copy);
    }
    error.clear();
    auto accepted = PluginHostProcess::launch(options, error);
    CHECK(accepted != nullptr);
    if (!accepted) {
        std::fprintf(stderr, "signed launch failed: %s\n", error.c_str());
    } else {
        CHECK(accepted->alive());
        CHECK(accepted->commands().size() == 3);
    }
    accepted.reset();

    // 篡改插件内容后验签失败。
    {
        std::ofstream out(copy, std::ios::binary | std::ios::app);
        out << "tampered";
    }
    error.clear();
    auto tampered = PluginHostProcess::launch(options, error);
    CHECK(tampered == nullptr);
    CHECK(error.find("signature") != std::string::npos);

    std::filesystem::remove_all(root, ec);
}

void test_health_limits_and_log(const char* host_exe, const char* plugin) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "fenestra-plugin-host-health-test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    const std::filesystem::path log_path = root / "plugin-host.log";

    auto options = make_options(host_exe, plugin);
    options.heartbeat_interval = std::chrono::milliseconds(100);
    options.log_path = log_path;
    // 上限取得足够宽松：验证 Job/rlimit 生效且不影响正常加载。
    options.limits.max_memory_mb = 512;
    options.limits.max_cpu_seconds = 60;

    std::string error;
    auto host_process = PluginHostProcess::launch(options, error);
    CHECK(host_process != nullptr);
    if (!host_process) {
        std::fprintf(stderr, "launch with limits failed: %s\n", error.c_str());
        std::filesystem::remove_all(root, ec);
        return;
    }
    CommandRegistry commands;
    CHECK(host_process->attach(commands, error));
    CHECK(host_process->healthy());
    // 等待多个心跳周期，确认 Event 帧被主进程消费而非请求超时。
    std::this_thread::sleep_for(std::chrono::milliseconds(350));
    CHECK(host_process->healthy());
    CHECK(commands.invoke("plugin.echo", "").has_value());

    // 日志按 JSON Lines 落盘，至少包含启动与加载记录。
    CHECK(std::filesystem::exists(log_path));
    if (std::filesystem::exists(log_path)) {
        std::ifstream in(log_path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        CHECK(text.find("plugin host started") != std::string::npos);
        CHECK(text.find("plugin loaded") != std::string::npos);
    }

    // 宿主被终止后心跳停止，healthy() 立即转为 false。
    host_process->kill();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(!host_process->alive());
    CHECK(!host_process->healthy());

    host_process.reset();
    std::filesystem::remove_all(root, ec);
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
    test_signature_policy(argv[1], argv[2]);
    test_health_limits_and_log(argv[1], argv[2]);
    test_crash_isolation(argv[1], argv[3]);
    test_bad_capability(argv[1], argv[4]);
    test_missing_paths(argv[1]);

    std::printf("plugin_host_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
