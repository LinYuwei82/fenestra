#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace fns::kernel {

// 插件签名策略：AllowUnsigned 在缺少签名文件时放行，但存在签名时仍严格校验。
enum class PluginSignaturePolicy : std::uint8_t {
    AllowUnsigned = 0,
    Require = 1,
};

enum class PluginSignatureStatus : std::uint8_t {
    Valid,
    Missing,
    Malformed,
    Mismatch,
    CryptoUnavailable,
    IoError,
};

struct PluginSignatureOptions {
    PluginSignaturePolicy policy = PluginSignaturePolicy::AllowUnsigned;
    // 32 字节 Ed25519 公钥的十六进制（可带 ed25519: 前缀）；验签时必填。
    std::string public_key_hex;
    // 签名文件路径；为空时使用 <plugin>.sig。
    std::filesystem::path signature_file;
};

struct PluginSignatureResult {
    PluginSignatureStatus status = PluginSignatureStatus::Valid;
    std::string message;

    bool ok() const noexcept { return status == PluginSignatureStatus::Valid; }
};

// 对插件动态库的完整字节做 Ed25519 验签。
// 签名文件为文本：可选 `ed25519:` 前缀 + 128 位十六进制签名（64 字节），允许首尾空白。
PluginSignatureResult verify_plugin_signature(const std::filesystem::path& plugin,
                                              const PluginSignatureOptions& options);

}  // namespace fns::kernel
