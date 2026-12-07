#include <filesystem>
#include <system_error>
#include <utility>

#include "apply_detail.h"
#include "fns/updater_back/version.h"

namespace fns::updater_back::detail {

std::expected<std::filesystem::path, UpdateError> verify_installed(const NsisOptions& options) {
    namespace fs = std::filesystem;

    // M-A：校验目标必填——空即无条件判成功的路径在结构上不可达（#17 契约收紧）。
    if (options.installed_path.empty()) {
        return std::unexpected(UpdateError::ApplyVerifyFailed);
    }
    // M-B：安装器退 0 但未落地 → 失败。
    std::error_code ec;
    if (!fs::exists(options.installed_path, ec)) {
        return std::unexpected(UpdateError::ApplyVerifyFailed);
    }
    // M-C：未配置期望版本 → 仅存在性校验即通过。
    if (options.expected_version.empty()) {
        return options.installed_path;
    }
    const fs::path target =
        options.installed_exe.empty() ? options.installed_path : options.installed_exe;

    // M-D：版本回读（注入缝优先；非 Windows 无默认 probe 能力，不得误通过）。
#if defined(_WIN32)
    auto read =
        options.version_probe ? options.version_probe(target) : default_version_probe(target);
#else
    if (!options.version_probe) {
        return std::unexpected(UpdateError::ApplyVerifyFailed);
    }
    auto read = options.version_probe(target);
#endif
    if (!read) {
        return std::unexpected(UpdateError::ApplyVerifyFailed);
    }
    // M-E：parse_version 语义比对而非字符串等值（#28 口径，规范化差异不误杀）。
    auto want = parse_version(options.expected_version);
    auto got = parse_version(*read);
    if (!want || !got || *got != *want) {
        return std::unexpected(UpdateError::ApplyVerifyFailed);
    }
    return options.installed_path;
}

}  // namespace fns::updater_back::detail
