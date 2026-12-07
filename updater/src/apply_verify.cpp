#include <filesystem>
#include <system_error>
#include <utility>

#include "apply_detail.h"
#include "fns/updater/version.h"

namespace fns::updater::detail {

namespace fs = std::filesystem;

std::expected<fs::path, UpdateError> verify_installed(const NsisOptions& options) {
    // M-A：校验目标必填。「installed_path 为空 ⇒ 无条件成功」这条路径在结构上不可达。
    if (options.installed_path.empty()) {
        return std::unexpected(UpdateError::ApplyVerifyFailed);
    }
    // M-B：安装器退 0 但什么都没落地＝失败。
    std::error_code ec;
    if (!fs::exists(options.installed_path, ec)) {
        return std::unexpected(UpdateError::ApplyVerifyFailed);
    }
    // M-C：未配置期望版本＝存在性校验即通过（调用方明确放弃了版本证据）。
    if (options.expected_version.empty()) {
        return options.installed_path;
    }
    const fs::path target =
        options.installed_exe.empty() ? options.installed_path : options.installed_exe;

    // M-D：版本回读。注入缝优先；非 Windows 没有默认回读能力，不得因「读不到」而放行。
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
    // M-E：按 parse_version 语义比对，不做字符串等值——"01.4.2" 这类前导零写法、
    // 以及 "1.10.2" 对 "1.4.2" 的数值序都不该被字典序误判。
    // 宽容度以 Version 的语法为界：段数不等于 3 或带空白/前缀的回读结果仍判失败，
    // 调用方的 version_probe 须自己归一成规范三段串。
    const auto want = parse_version(options.expected_version);
    const auto got = parse_version(*read);
    if (!want || !got || *got != *want) {
        return std::unexpected(UpdateError::ApplyVerifyFailed);
    }
    return options.installed_path;
}

}  // namespace fns::updater::detail
