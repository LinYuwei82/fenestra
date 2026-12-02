// 阶段四：插件清单元信息、原地热重载、代理命令替换与失败回滚。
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
#include "fns/kernel/plugin_manifest.h"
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

using namespace std::chrono_literals;
using fns::kernel::CommandRegistry;
using fns::kernel::PluginHostOptions;
using fns::kernel::PluginHostProcess;
using fns::kernel::PluginSignatureOptions;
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
    const auto bytes =
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(text.data()), text.size());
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

std::filesystem::path make_temp_root(std::string_view name) {    const std::filesystem::path root = std::filesystem::temp_directory_path() / name;
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    return root;
}

std::filesystem::path copy_plugin(const std::filesystem::path& root,
                                  const std::filesystem::path& source, std::string_view prefix) {
    const std::filesystem::path target = root / (std::string(prefix) + source.filename().string());
    std::error_code ec;
    std::filesystem::copy_file(source, target, std::filesystem::copy_options::overwrite_existing,
                               ec);
    CHECK(!ec);
    return target;
}

void write_manifest(const std::filesystem::path& plugin, std::string_view text) {
    std::ofstream out(fns::kernel::plugin_manifest_path(plugin), std::ios::binary);
    out << text;
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// 元信息回传、成功热重载时命令全量替换，以及重载前等待运行中的旧命令结束。
void test_reload_switches_commands(const char* host_exe, const char* sample,
                                   const char* reload_plugin, const char* bad_plugin) {
    CommandRegistry commands;
    std::string error;
    auto host = PluginHostProcess::launch(make_options(host_exe, sample), error);
    CHECK(host != nullptr);
    if (!host) {
        std::fprintf(stderr, "launch sample failed: %s\n", error.c_str());
        return;
    }
    CHECK(host->plugin_name() == std::filesystem::path(sample).stem().string());
    CHECK(host->plugin_version().empty());
    CHECK(host->plugin_abi() == fns::kernel::kPluginAbiVersion);
    CHECK(host->commands().size() == 3);
    CHECK(host->attach(commands, error));
    CHECK(commands.invoke("plugin.echo", "").value_or("") == "plugin-ok");

    // 旧插件命令仍在执行时触发重载：宿主应先排空再替换。
    std::string slow_result;
    std::thread slow([&] { slow_result = commands.invoke("plugin.slow", "").value_or(""); });
    std::this_thread::sleep_for(50ms);
    const auto started = std::chrono::steady_clock::now();
    error.clear();
    CHECK(host->reload(reload_plugin, error));
    const auto elapsed = std::chrono::steady_clock::now() - started;
    slow.join();
    CHECK(slow_result == "slow-ok");
    CHECK(elapsed >= 200ms);
    if (!error.empty()) {
        std::fprintf(stderr, "reload failed: %s\n", error.c_str());
    }

    CHECK(host->plugin_name() == std::filesystem::path(reload_plugin).stem().string());
    CHECK(host->plugin_abi() == fns::kernel::kPluginAbiVersion);
    CHECK(host->commands().size() == 2);
    CHECK(commands.find("plugin.sleep") == nullptr);
    CHECK(commands.find("plugin.extra") != nullptr);
    CHECK(commands.invoke("plugin.echo", "").value_or("") == "reload-ok");

    // 新插件非法：宿主拒绝并保留旧插件，代理命令不变。
    error.clear();
    CHECK(!host->reload(bad_plugin, error));
    CHECK(!error.empty());
    CHECK(commands.invoke("plugin.echo", "").value_or("") == "reload-ok");
    CHECK(commands.invoke("plugin.extra", "").value_or("") == "extra-ok");
    CHECK(host->plugin_name() == std::filesystem::path(reload_plugin).stem().string());

    // 路径不存在同样保留旧插件。
    error.clear();
    CHECK(!host->reload("definitely-missing-reload.fnsplugin", error));
    CHECK(commands.invoke("plugin.extra", "").value_or("") == "extra-ok");
}

// 清单提供名称/版本/ABI；不兼容清单在加载与重载时都被拒绝。
void test_manifest_metadata(const char* host_exe, const char* sample, const char* bad_plugin) {
    const std::filesystem::path root = make_temp_root("fenestra-plugin-reload-manifest");
    const std::filesystem::path good = copy_plugin(root, sample, "manifest-");
    write_manifest(good,
                   "# 插件清单\nname=demo.plugin\nversion=2.3.4\nabi=1\n"
                   "min_host=0.0.1\nmax_host=9.9.9\n");

    CommandRegistry commands;
    std::string error;
    auto host = PluginHostProcess::launch(make_options(host_exe, good.string().c_str()), error);
    CHECK(host != nullptr);
    if (!host) {
        std::fprintf(stderr, "manifest launch failed: %s\n", error.c_str());
        std::filesystem::remove_all(root);
        return;
    }
    CHECK(host->plugin_name() == "demo.plugin");
    CHECK(host->plugin_version() == "2.3.4");
    CHECK(host->plugin_abi() == 1);
    CHECK(host->attach(commands, error));

    // 目标插件声明 ABI=2：重载失败且旧清单与命令保持不变。
    const std::filesystem::path abi2 = copy_plugin(root, sample, "abi2-");
    write_manifest(abi2, "name=abi2\nversion=1.0.0\nabi=2\n");
    error.clear();
    CHECK(!host->reload(abi2, error));
    CHECK(error.find("manifest") != std::string::npos);
    CHECK(host->plugin_name() == "demo.plugin");
    CHECK(commands.invoke("plugin.echo", "").value_or("") == "plugin-ok");

    // 清单语法错误带行号；加载阶段直接拒绝。
    const std::filesystem::path malformed = copy_plugin(root, sample, "malformed-");
    write_manifest(malformed, "name=bad\nversion=1.2\nabi=1\n");
    error.clear();
    auto rejected = PluginHostProcess::launch(make_options(host_exe, malformed.string().c_str()),
                                              error);
    CHECK(rejected == nullptr);
    CHECK(error.find("line 2") != std::string::npos);

    // 非法插件经由清单之外的常规路径失败时同样保留旧插件。
    error.clear();
    CHECK(!host->reload(bad_plugin, error));
    CHECK(host->plugin_name() == "demo.plugin");

    // 宿主仍映射着临时目录中的插件副本，必须先释放再删除。
    host.reset();
    rejected.reset();
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}

// 重载时更新签名策略：未签名目标被拒绝，补签名后可切换。
void test_reload_signature(const char* host_exe, const char* sample) {
    const std::filesystem::path root = make_temp_root("fenestra-plugin-reload-signature");
    const std::filesystem::path target = copy_plugin(root, sample, "signed-");

    CommandRegistry commands;
    std::string error;
    auto host = PluginHostProcess::launch(make_options(host_exe, sample), error);
    CHECK(host != nullptr);
    if (!host) {
        std::filesystem::remove_all(root);
        return;
    }
    CHECK(host->attach(commands, error));

    PluginSignatureOptions signature;
    signature.policy = PluginSignaturePolicy::Require;
    signature.public_key_hex = std::string(kPublicHex);

    error.clear();
    CHECK(!host->reload(target, signature, error));
    CHECK(error.find("signature") != std::string::npos);
    CHECK(commands.invoke("plugin.echo", "").value_or("") == "plugin-ok");

    {
        std::ofstream out(target.string() + ".sig", std::ios::binary | std::ios::trunc);
        out << sign_file_hex(target);
    }
    error.clear();
    CHECK(host->reload(target, signature, error));
    CHECK(commands.invoke("plugin.echo", "").value_or("") == "plugin-ok");

    // 释放宿主后再删除被映射的临时插件。
    host.reset();
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}

// 磁盘安装更新：原子替换目标文件与侧车，加载失败时回滚磁盘并恢复旧插件。
void test_install_update(const char* host_exe, const char* sample, const char* reload_plugin,
                         const char* bad_plugin) {
    const std::filesystem::path root = make_temp_root("fenestra-plugin-install-host");
    const std::filesystem::path target = root / "installed-plugin.dll";
    std::error_code ec;
    std::filesystem::copy_file(sample, target, std::filesystem::copy_options::overwrite_existing,
                               ec);
    CHECK(!ec);

    const std::filesystem::path source = root / "update-source.dll";
    std::filesystem::copy_file(reload_plugin, source,
                               std::filesystem::copy_options::overwrite_existing, ec);
    CHECK(!ec);
    {
        std::ofstream out(source.string() + ".sig", std::ios::binary | std::ios::trunc);
        out << sign_file_hex(source);
    }
    write_manifest(source,
                   "name=demo.updated\nversion=3.0.0\nabi=1\nmin_host=0.0.1\nmax_host=9.9.9\n");

    CommandRegistry commands;
    std::string error;
    auto host = PluginHostProcess::launch(make_options(host_exe, target.string().c_str()), error);
    CHECK(host != nullptr);
    if (!host) {
        std::fprintf(stderr, "install launch failed: %s\n", error.c_str());
        std::filesystem::remove_all(root, ec);
        return;
    }
    CHECK(host->attach(commands, error));
    CHECK(commands.invoke("plugin.echo", "").value_or("") == "plugin-ok");

    PluginSignatureOptions signature;
    signature.policy = PluginSignaturePolicy::Require;
    signature.public_key_hex = std::string(kPublicHex);

    error.clear();
    CHECK(host->install_update(source, signature, error));
    if (!error.empty()) {
        std::fprintf(stderr, "install update failed: %s\n", error.c_str());
    }
    CHECK(host->plugin_name() == "demo.updated");
    CHECK(host->plugin_version() == "3.0.0");
    CHECK(host->commands().size() == 2);
    CHECK(commands.find("plugin.sleep") == nullptr);
    CHECK(commands.find("plugin.extra") != nullptr);
    CHECK(commands.invoke("plugin.echo", "").value_or("") == "reload-ok");
    CHECK(read_file(target) == read_file(source));
    CHECK(std::filesystem::exists(fns::kernel::plugin_manifest_path(target)));

    // 未签名源被拒绝：目标文件与旧插件都保持不变。
    const std::filesystem::path unsigned_source = copy_plugin(root, sample, "unsigned-update-");
    error.clear();
    CHECK(!host->install_update(unsigned_source, signature, error));
    CHECK(error.find("signature") != std::string::npos);
    CHECK(commands.invoke("plugin.extra", "").value_or("") == "extra-ok");
    CHECK(read_file(target) == read_file(source));

    // 签名合法但插件注册失败：磁盘回滚到上一版并恢复旧插件。
    const std::filesystem::path bad_source = copy_plugin(root, bad_plugin, "bad-update-");
    {
        std::ofstream out(bad_source.string() + ".sig", std::ios::binary | std::ios::trunc);
        out << sign_file_hex(bad_source);
    }
    write_manifest(bad_source, "name=broken\nversion=9.9.9\nabi=1\n");
    error.clear();
    CHECK(!host->install_update(bad_source, signature, error));
    CHECK(error.find("capability") != std::string::npos);
    CHECK(host->plugin_name() == "demo.updated");
    CHECK(commands.invoke("plugin.extra", "").value_or("") == "extra-ok");
    CHECK(read_file(target) == read_file(source));

    host.reset();
    std::filesystem::remove_all(root, ec);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr,
                     "usage: plugin_host_reload_test <host> <sample> <reload-plugin> <bad-plugin>\n");
        return 2;
    }
    test_reload_switches_commands(argv[1], argv[2], argv[3], argv[4]);
    test_manifest_metadata(argv[1], argv[2], argv[4]);
    test_reload_signature(argv[1], argv[2]);
    test_install_update(argv[1], argv[2], argv[3], argv[4]);

    std::printf("plugin_host_reload_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
