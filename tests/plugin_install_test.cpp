// 磁盘级安装：验签、清单校验、原子替换、失败回滚与备份清理。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>

#include "fns/kernel/plugin_install.h"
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

using fns::kernel::install_plugin;
using fns::kernel::PluginInstallOptions;
using fns::kernel::PluginInstallStatus;
using fns::kernel::PluginSignaturePolicy;
using fns::kernel::plugin_manifest_path;
using fns::kernel::rollback_plugin_install;

// RFC 8032 测试私钥（seed || public key）与对应公钥，仅用于测试验签链路。
constexpr std::string_view kSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
constexpr std::string_view kPublicHex =
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void write_file(const std::filesystem::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string sign_text(std::string_view text) {
    const auto bytes = std::span<const std::byte>(
        reinterpret_cast<const std::byte*>(text.data()), text.size());
    const auto key = fns::updater::decode_hex(kSecretHex);
    const auto signature = fns::updater::sign_ed25519(bytes, *key);
    return fns::updater::encode_hex(*signature);
}

PluginInstallOptions make_options(const std::filesystem::path& source,
                                  const std::filesystem::path& target) {
    PluginInstallOptions options;
    options.source = source;
    options.target = target;
    options.signature.policy = PluginSignaturePolicy::Require;
    options.signature.public_key_hex = std::string(kPublicHex);
    return options;
}

void test_install_and_rollback() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "fenestra-plugin-install-test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / "src", ec);

    const std::filesystem::path target = root / "target.dll";
    write_file(target, "old-binary");
    write_file(target.string() + ".sig", "old-sig");
    write_file(plugin_manifest_path(target), "name=old\nversion=0.0.1\nabi=1\n");

    const std::filesystem::path source = root / "src" / "new.dll";
    write_file(source, "new-binary");
    write_file(source.string() + ".sig", sign_text("new-binary"));
    write_file(plugin_manifest_path(source),
               "name=demo\nversion=2.0.0\nabi=1\nmin_host=0.0.1\nmax_host=9.9.9\n");

    const auto installed = install_plugin(make_options(source, target));
    CHECK(installed.ok());
    if (!installed.ok()) {
        std::fprintf(stderr, "install failed: %s\n", installed.message.c_str());
        std::filesystem::remove_all(root, ec);
        return;
    }
    CHECK(installed.entries.size() == 3);
    CHECK(read_file(target) == "new-binary");
    CHECK(read_file(target.string() + ".sig") == sign_text("new-binary"));
    CHECK(read_file(plugin_manifest_path(target)).find("2.0.0") != std::string::npos);

    rollback_plugin_install(installed);
    CHECK(read_file(target) == "old-binary");
    CHECK(read_file(target.string() + ".sig") == "old-sig");
    CHECK(read_file(plugin_manifest_path(target)).find("0.0.1") != std::string::npos);

    std::filesystem::remove_all(root, ec);
}

void test_finalize_removes_backups() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "fenestra-plugin-install-finalize";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    const std::filesystem::path target = root / "target.dll";
    write_file(target, "old-binary");
    const std::filesystem::path source = root / "new.dll";
    write_file(source, "new-binary");
    write_file(source.string() + ".sig", sign_text("new-binary"));

    auto installed = install_plugin(make_options(source, target));
    CHECK(installed.ok());
    CHECK(read_file(target) == "new-binary");
    fns::kernel::finalize_plugin_install(installed);
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        CHECK(entry.path().filename().string().find(".bak-") == std::string::npos);
    }
    std::filesystem::remove_all(root, ec);
}

void test_rejections_leave_target_untouched() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "fenestra-plugin-install-reject";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / "src", ec);
    const std::filesystem::path target = root / "target.dll";
    write_file(target, "old-binary");
    write_file(plugin_manifest_path(target), "name=old\nversion=0.0.1\nabi=1\n");

    // 未签名：Require 策略拒绝。
    const std::filesystem::path unsigned_source = root / "src" / "unsigned.dll";
    write_file(unsigned_source, "unsigned");
    auto rejected = install_plugin(make_options(unsigned_source, target));
    CHECK(rejected.status == PluginInstallStatus::SignatureRejected);
    CHECK(read_file(target) == "old-binary");

    // 清单 ABI 不兼容：拒绝且不替换。
    const std::filesystem::path incompatible = root / "src" / "incompatible.dll";
    write_file(incompatible, "incompatible");
    write_file(incompatible.string() + ".sig", sign_text("incompatible"));
    write_file(plugin_manifest_path(incompatible), "name=bad\nversion=1.0.0\nabi=99\n");
    rejected = install_plugin(make_options(incompatible, target));
    CHECK(rejected.status == PluginInstallStatus::ManifestRejected);
    CHECK(read_file(target) == "old-binary");

    // 源文件缺失。
    rejected = install_plugin(make_options(root / "src" / "missing.dll", target));
    CHECK(rejected.status == PluginInstallStatus::InvalidArgument);

    std::filesystem::remove_all(root, ec);
}

void test_allow_unsigned_removes_stale_sidecars() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "fenestra-plugin-install-sidecars";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    const std::filesystem::path target = root / "target.dll";
    write_file(target, "old-binary");
    write_file(target.string() + ".sig", "old-sig");
    write_file(plugin_manifest_path(target), "name=old\nversion=0.0.1\nabi=1\n");

    const std::filesystem::path source = root / "new.dll";
    write_file(source, "new-binary");
    PluginInstallOptions options;
    options.source = source;
    options.target = target;
    options.signature.policy = PluginSignaturePolicy::AllowUnsigned;

    const auto installed = install_plugin(options);
    CHECK(installed.ok());
    CHECK(read_file(target) == "new-binary");
    CHECK(!std::filesystem::exists(target.string() + ".sig"));
    CHECK(!std::filesystem::exists(plugin_manifest_path(target)));

    rollback_plugin_install(installed);
    CHECK(read_file(target) == "old-binary");
    CHECK(read_file(target.string() + ".sig") == "old-sig");
    CHECK(std::filesystem::exists(plugin_manifest_path(target)));

    std::filesystem::remove_all(root, ec);
}

}  // namespace

int main() {
    test_install_and_rollback();
    test_finalize_removes_backups();
    test_rejections_leave_target_untouched();
    test_allow_unsigned_removes_stale_sidecars();

    std::printf("plugin_install_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
