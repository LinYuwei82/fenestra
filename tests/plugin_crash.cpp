// 崩溃样例插件：命令被调用时直接 abort 宿主进程，用于验证崩溃隔离。
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "fns/kernel/plugin.h"

namespace {

const char* handle_crash(const char*, std::size_t, void*) { std::abort(); }

}  // namespace

FNS_PLUGIN_EXPORT int fns_plugin_entry(std::uint32_t abi_version,
                                       const fns::kernel::PluginHost* host) {
    if (abi_version != fns::kernel::kPluginAbiVersion || host == nullptr ||
        host->register_command == nullptr) {
        return 1;
    }
    return host->register_command(host->user, "plugin.crash", "plugin.crash", &handle_crash);
}
