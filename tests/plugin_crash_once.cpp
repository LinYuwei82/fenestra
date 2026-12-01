// 一次性崩溃样例：首次调用 crash 命令时创建标记文件并 abort；
// 宿主重建后再次调用直接返回成功，用于验证崩溃后自动重建链路。
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "fns/kernel/plugin.h"

namespace {

const char* handle_echo(const char*, std::size_t, void*) { return "recovered"; }

std::string crash_marker() {
#if defined(_WIN32)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "FNS_PLUGIN_CRASH_MARKER") != 0 || value == nullptr) {
        return {};
    }
    std::string marker(value);
    std::free(value);
    return marker;
#else
    const char* value = std::getenv("FNS_PLUGIN_CRASH_MARKER");
    return value != nullptr ? std::string(value) : std::string();
#endif
}

const char* handle_crash(const char*, std::size_t, void*) {
    const std::string marker = crash_marker();
    if (!marker.empty()) {
        std::error_code error;
        if (std::filesystem::exists(marker, error)) {
            return "recovered";
        }
        std::ofstream(marker).close();
    }
    std::abort();
}

}  // namespace

FNS_PLUGIN_EXPORT int fns_plugin_entry(std::uint32_t abi_version,
                                       const fns::kernel::PluginHost* host) {
    if (abi_version != fns::kernel::kPluginAbiVersion || host == nullptr ||
        host->register_command == nullptr) {
        return 1;
    }
    if (host->register_command(host->user, "plugin.crash", "plugin.crash", &handle_crash) != 0) {
        return 1;
    }
    return host->register_command(host->user, "plugin.echo", "plugin.echo", &handle_echo);
}
