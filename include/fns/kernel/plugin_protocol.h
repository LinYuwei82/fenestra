#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/plugin_signature.h"

namespace fns::kernel {

// 主进程与插件宿主进程之间的协议版本；与插件 ABI 版本独立，握手时分别校验。
// v2 起加载报文携带签名策略与公钥。
inline constexpr std::uint32_t kPluginHostProtocolVersion = 2;

// 控制面 method（帧头 method 字段）。业务命令直接使用插件命令名。
inline constexpr std::string_view kPluginHostHelloMethod = "host.hello";
inline constexpr std::string_view kPluginHostReadyMethod = "host.ready";
inline constexpr std::string_view kPluginHostLoadMethod = "host.load";
// 宿主定期发送 Event 心跳；主进程据此判断宿主是否仍然健康。
inline constexpr std::string_view kPluginHostPingMethod = "host.ping";

// 握手信息：协议版本、插件 ABI 版本与宿主进程号。
struct PluginHostHello {
    std::uint32_t protocol = 0;
    std::uint32_t abi = 0;
    std::uint32_t pid = 0;
};

std::string encode_plugin_hello(const PluginHostHello& hello);
std::optional<PluginHostHello> parse_plugin_hello(std::string_view payload);

// 加载请求：v2\0timeout_ms\0serial\0signature_policy\0public_key\0utf8 路径
// （路径可含任意字节，按长度取剩余部分）。
struct PluginHostLoadRequest {
    int command_timeout_ms = 30000;
    bool serial = false;
    PluginSignaturePolicy signature_policy = PluginSignaturePolicy::AllowUnsigned;
    std::string public_key;
    std::filesystem::path plugin;
};

std::string encode_plugin_load(const PluginHostLoadRequest& request);
std::optional<PluginHostLoadRequest> parse_plugin_load(std::string_view payload);

// 命令清单：每行 `name\tcapability\n`。
struct PluginCommandInfo {
    std::string name;
    std::string capability;
};

std::string encode_plugin_commands(const std::vector<PluginCommandInfo>& commands);
std::optional<std::vector<PluginCommandInfo>> parse_plugin_commands(std::string_view payload);

}  // namespace fns::kernel
