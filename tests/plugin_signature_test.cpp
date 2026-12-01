// 插件签名：Ed25519 验签、签名策略、篡改与格式错误。
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/plugin_signature.h"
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

// RFC 8032 测试密钥：64 字节私钥（seed || public key）与对应公钥。
constexpr std::string_view kSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
constexpr std::string_view kPublicHex =
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";

std::vector<std::byte> read_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::byte> bytes(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        bytes[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return bytes;
}

void write_text(const std::filesystem::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string sign_hex(std::span<const std::byte> message) {
    const auto key = fns::updater::decode_hex(kSecretHex);
    const auto signature = fns::updater::sign_ed25519(message, *key);
    return fns::updater::encode_hex(*signature);
}

fns::kernel::PluginSignatureResult check(const std::filesystem::path& plugin,
                                         fns::kernel::PluginSignaturePolicy policy,
                                         std::string_view public_key) {
    fns::kernel::PluginSignatureOptions options;
    options.policy = policy;
    options.public_key_hex = std::string(public_key);
    return fns::kernel::verify_plugin_signature(plugin, options);
}

}  // namespace

int main() {
    using fns::kernel::PluginSignaturePolicy;
    using fns::kernel::PluginSignatureStatus;

    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "fenestra-plugin-signature-test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    const std::filesystem::path plugin = root / "sample.fnsplugin";
    const std::filesystem::path signature = root / "sample.fnsplugin.sig";
    write_text(plugin, "plugin-bytes-v1");
    const auto plugin_bytes = read_bytes(plugin);

    // 无签名：AllowUnsigned 放行，Require 拒绝。
    CHECK(check(plugin, PluginSignaturePolicy::AllowUnsigned, kPublicHex).ok());
    const auto missing = check(plugin, PluginSignaturePolicy::Require, kPublicHex);
    CHECK(!missing.ok());
    CHECK(missing.status == PluginSignatureStatus::Missing);

    // 合法签名：带 ed25519: 前缀与尾随换行也能解析。
    write_text(signature, "ed25519:" + sign_hex(plugin_bytes) + "\n");
    const auto valid = check(plugin, PluginSignaturePolicy::Require, kPublicHex);
    CHECK(valid.ok());
    CHECK(check(plugin, PluginSignaturePolicy::AllowUnsigned, kPublicHex).ok());

    // 篡改插件内容后签名不再匹配。
    write_text(plugin, "plugin-bytes-v2");
    const auto tampered = check(plugin, PluginSignaturePolicy::Require, kPublicHex);
    CHECK(!tampered.ok());
    CHECK(tampered.status == PluginSignatureStatus::Mismatch);
    write_text(plugin, "plugin-bytes-v1");

    // 签名文件与公钥格式非法。
    write_text(signature, "not-hex");
    const auto malformed = check(plugin, PluginSignaturePolicy::Require, kPublicHex);
    CHECK(!malformed.ok());
    CHECK(malformed.status == PluginSignatureStatus::Malformed);

    write_text(signature, sign_hex(read_bytes(plugin)));
    const auto bad_key = check(plugin, PluginSignaturePolicy::Require, "abcd");
    CHECK(!bad_key.ok());
    CHECK(bad_key.status == PluginSignatureStatus::Malformed);

    // 插件文件缺失时归为 IO 错误而不是签名不匹配（存在签名文件才会走到读取插件）。
    write_text(root / "missing.fnsplugin.sig", sign_hex(plugin_bytes));
    const auto missing_plugin =
        check(root / "missing.fnsplugin", PluginSignaturePolicy::AllowUnsigned, kPublicHex);
    CHECK(!missing_plugin.ok());
    CHECK(missing_plugin.status == PluginSignatureStatus::IoError);

    std::filesystem::remove_all(root, ec);
    std::printf("plugin_signature_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
