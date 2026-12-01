#include "fns/kernel/plugin_signature.h"

#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/updater/signature.h"

namespace fns::kernel {
namespace {

std::string_view trim(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::string strip_ed25519_prefix(std::string_view text) {
    constexpr std::string_view prefix = "ed25519:";
    return std::string(text.starts_with(prefix) ? text.substr(prefix.size()) : text);
}

std::optional<std::vector<std::byte>> read_binary_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::vector<std::byte> bytes;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    bytes.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        bytes[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return bytes;
}

std::optional<std::string> read_text_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

PluginSignatureResult fail(PluginSignatureStatus status, std::string message) {
    return PluginSignatureResult{status, std::move(message)};
}

}  // namespace

PluginSignatureResult verify_plugin_signature(const std::filesystem::path& plugin,
                                              const PluginSignatureOptions& options) {
    const std::filesystem::path signature_path =
        options.signature_file.empty() ? std::filesystem::path(plugin.string() + ".sig")
                                       : options.signature_file;

    std::error_code ec;
    const bool signature_exists = std::filesystem::exists(signature_path, ec);
    if (ec) {
        return fail(PluginSignatureStatus::IoError, "无法检查签名文件 " + signature_path.string());
    }
    if (!signature_exists) {
        if (options.policy == PluginSignaturePolicy::AllowUnsigned) {
            return PluginSignatureResult{};
        }
        return fail(PluginSignatureStatus::Missing, "缺少插件签名文件 " + signature_path.string());
    }

    const auto plugin_bytes = read_binary_file(plugin);
    if (!plugin_bytes) {
        return fail(PluginSignatureStatus::IoError, "无法读取插件 " + plugin.string());
    }
    const auto signature_text = read_text_file(signature_path);
    if (!signature_text) {
        return fail(PluginSignatureStatus::IoError, "无法读取签名文件 " + signature_path.string());
    }

    const auto signature = fns::updater::decode_hex(strip_ed25519_prefix(trim(*signature_text)));
    if (!signature || signature->size() != 64) {
        return fail(PluginSignatureStatus::Malformed, "签名文件需要 64 字节十六进制签名");
    }

    const auto public_key =
        fns::updater::decode_hex(strip_ed25519_prefix(trim(options.public_key_hex)));
    if (!public_key || public_key->size() != 32) {
        return fail(PluginSignatureStatus::Malformed, "公钥需要 32 字节十六进制");
    }

    const auto verified = fns::updater::verify_ed25519(std::span<const std::byte>(*plugin_bytes),
                                                       std::span<const std::byte>(*signature),
                                                       std::span<const std::byte>(*public_key));
    if (!verified) {
        return fail(PluginSignatureStatus::CryptoUnavailable, "Ed25519 验签后端不可用");
    }
    if (!*verified) {
        return fail(PluginSignatureStatus::Mismatch, "签名与插件内容不匹配");
    }
    return PluginSignatureResult{};
}

}  // namespace fns::kernel
