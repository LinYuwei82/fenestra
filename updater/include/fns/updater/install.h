#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "fns/crypto/sha512.h"
#include "fns/updater/apply.h"
#include "fns/updater/download.h"
#include "fns/updater/error.h"

namespace fns::updater {

// 待装标记（Q1 默认档 DeferredAtStartup 的落地件）。
// 退出路径一行安装代码都不做，只把「已核对过摘要的成品＋它的证据」留在本地；
// 下一次启动早期由 install_pending_at_startup 补装，装完重启一次。
struct PendingInstall {
    std::filesystem::path package;  // 成品绝对路径
    std::string version;            // 清单版本串（仅用于日志与版本回读比对）
    std::string sha512_b64;         // 清单声明的摘要（base64），复算比对的唯一依据
};

// 标记文件路径固定在 download_dir 内，一个目录一份待装（更新器不并发装两个版本）。
std::filesystem::path pending_install_path(const std::filesystem::path& download_dir);

// 写出／读回／清除标记。读不到文件＝nullopt（首次运行或已装完，不是错误）；
// 文件在但形态不合法＝InvalidManifest，且**不**擅自删（可能是并发写坏，交调用方裁）。
std::expected<void, UpdateError> write_pending_install(const std::filesystem::path& download_dir,
                                                       const PendingInstall& entry);
std::expected<std::optional<PendingInstall>, UpdateError> read_pending_install(
    const std::filesystem::path& download_dir);
std::expected<void, UpdateError> clear_pending_install(const std::filesystem::path& download_dir);

// 流式复算成品摘要并与清单值比对（按解码后的字节比，不按 base64 串比）。
// 文件缺失或读失败＝IoError；不匹配＝false（调用方换算成 HashMismatch）。
std::expected<bool, UpdateError> verify_package_digest(const std::filesystem::path& package,
                                                       std::string_view sha512_b64);

struct DeferredInstallOutcome {
    bool installed = false;   // 只有策略返回成功路径时才为 true
    std::filesystem::path path;
};

// 启动早期补装。顺序是硬约束：
//   读标记 → 复算摘要（不过＝删标记与坏包并返回 HashMismatch，绝不进入 apply）→
//   pre_apply／apply → 成功才清标记；失败保留标记（下次启动继续试）。
// relaunch_exe 非空＝装完立即以该映像重启（成功不返回，故调用方要在它之前完成自身收尾）。
std::expected<DeferredInstallOutcome, UpdateError> install_pending_at_startup(
    const std::filesystem::path& download_dir, ApplyStrategy& strategy,
    const std::filesystem::path& relaunch_exe = {},
    const std::vector<std::string>& relaunch_argv = {});

}  // namespace fns::updater
