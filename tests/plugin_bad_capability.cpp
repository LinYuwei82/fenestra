// 非法插件样例：注册空 capability 的命令，宿主必须拒绝。
#include <cstddef>
#include <cstdint>

#include "fns/kernel/plugin.h"

namespace {

const char* handle_open(const char*, std::size_t, void*) { return "should-not-register"; }

}  // namespace

FNS_PLUGIN_EXPORT int fns_plugin_entry(std::uint32_t abi_version,
                                       const fns::kernel::PluginHost* host) {
    if (abi_version != fns::kernel::kPluginAbiVersion || host == nullptr ||
        host->register_command == nullptr) {
        return 1;
    }
    // 空 capability：宿主回调应返回非零并拒绝注册。
    return host->register_command(host->user, "plugin.open", "", &handle_open);
}
