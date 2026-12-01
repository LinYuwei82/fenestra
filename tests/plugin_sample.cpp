// 测试插件：导出稳定 C 入口，注册一个返回固定文本的命令。
#include <cstddef>
#include <cstdint>

#include "fns/kernel/plugin.h"

namespace {

const char* handle_echo(const char*, std::size_t, void*) { return "plugin-ok"; }

}  // namespace

FNS_PLUGIN_EXPORT int fns_plugin_entry(std::uint32_t abi_version,
                                       const fns::kernel::PluginHost* host) {
    if (abi_version != fns::kernel::kPluginAbiVersion || host == nullptr ||
        host->register_command == nullptr) {
        return 1;
    }
    return host->register_command(host->user, "plugin.echo", "", &handle_echo);
}
