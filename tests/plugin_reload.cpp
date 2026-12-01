// 热重载测试插件：复用 plugin.echo 名称但返回不同结果，并注册额外命令。
#include <cstddef>
#include <cstdint>

#include "fns/kernel/plugin.h"

namespace {

const char* handle_echo(const char*, std::size_t, void*) { return "reload-ok"; }

const char* handle_extra(const char*, std::size_t, void*) { return "extra-ok"; }

}  // namespace

FNS_PLUGIN_EXPORT int fns_plugin_entry(std::uint32_t abi_version,
                                       const fns::kernel::PluginHost* host) {
    if (abi_version != fns::kernel::kPluginAbiVersion || host == nullptr ||
        host->register_command == nullptr) {
        return 1;
    }
    if (host->register_command(host->user, "plugin.echo", "plugin.echo", &handle_echo) != 0) {
        return 1;
    }
    return host->register_command(host->user, "plugin.extra", "plugin.extra", &handle_extra);
}
