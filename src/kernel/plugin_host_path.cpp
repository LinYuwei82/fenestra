#include "fns/kernel/plugin_host.h"

#include <filesystem>

namespace fns::kernel {

std::filesystem::path default_plugin_host_path(const std::filesystem::path& app_executable) {
#if defined(_WIN32)
    constexpr const char* kHostName = "fns_plugin_host.exe";
#else
    constexpr const char* kHostName = "fns_plugin_host";
#endif
    std::error_code error;
    const std::filesystem::path candidate = app_executable.parent_path() / kHostName;
    if (std::filesystem::exists(candidate, error)) {
        return candidate;
    }
    return {};
}

}  // namespace fns::kernel
