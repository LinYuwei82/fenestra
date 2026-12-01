// 测试插件：导出稳定 C 入口，注册带 capability 的命令。
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>

#include "fns/kernel/plugin.h"

namespace {

const char* handle_echo(const char*, std::size_t, void*) { return "plugin-ok"; }

const char* handle_sleep(const char*, std::size_t, void*) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return "plugin-late";
}

const char* handle_slow(const char*, std::size_t, void*) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    return "slow-ok";
}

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
    if (host->register_command(host->user, "plugin.sleep", "plugin.sleep", &handle_sleep) != 0) {
        return 1;
    }
    return host->register_command(host->user, "plugin.slow", "plugin.slow", &handle_slow);
}
