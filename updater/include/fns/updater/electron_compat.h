#pragma once

// electron-updater 迁移别名。存在的唯一理由：让「已经会写 electron 更新逻辑」的宿主
// 能在不改心智模型的前提下落到本模块，别名薄到只转调，不带第二套行为。
// 命名故意保留 electron 的 camelCase——这一层是给迁移者读的，不是给本模块内部用的。
//
// 对应关系（真源，文档与本页必须一致）：
//   autoUpdater.setFeedURL(url)            → UpdaterOptions::feed_url（Simple 档可直接吃 electron 清单）
//   autoUpdater.checkForUpdates()          → AutoUpdater::check_for_updates()
//   autoUpdater.autoDownload = true        → UpdaterOptions::auto_download
//   autoUpdater.on('checking')             → UpdateEventKind::Checking
//   autoUpdater.on('update-available')     → UpdateEventKind::Available
//   autoUpdater.on('update-not-available') → UpdateEventKind::UpToDate
//   autoUpdater.on('download-progress')    → UpdateEventKind::DownloadProgress
//   autoUpdater.on('update-downloaded')    → UpdateEventKind::Downloaded
//   autoUpdater.on('error')                → UpdateEventKind::Error
//   （electron 无对应格子）                  → UpdateEventKind::Cancelled＝update-cancelled
//   nextLaunchInstall()                    → installPendingUpdateIfAvailable()／InstallPolicy 见 kOnNextLaunch
//   autoUpdater.quitAndInstall()           → quitAndInstall()（需先自行让出单实例锁）
//   electron 的 sha512＋TLS 校验           → SecurityLevel::Simple（默认，另加包体签名核验）
//   electron 没有的清单防篡改／防重放       → SecurityLevel::High（Ed25519 信封＋release_seq 游标）
#include <expected>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "fns/updater/apply.h"
#include "fns/updater/config.h"
#include "fns/updater/error.h"
#include "fns/updater/install.h"

namespace fns::updater::electron {

// electron 文档里 "install on next launch" 的姿势，即本模块的默认档。
inline constexpr InstallPolicy kOnNextLaunch = InstallPolicy::DeferredAtStartup;

// 有 pending 就装、没有就当成功返回（electron nextLaunchInstall 的语义）。
// 待装标记本身按「读标记 → 复算摘要 → pre_apply／apply → 成功才清标记」的硬顺序处理，
// 与 install_pending_at_startup 同一实现，不另开一条路。
inline std::expected<DeferredInstallOutcome, UpdateError> installPendingUpdateIfAvailable(
    const std::filesystem::path& download_dir, ApplyStrategy& strategy,
    const std::filesystem::path& relaunch_exe = {},
    const std::vector<std::string>& relaunch_argv = {}) {
    return install_pending_at_startup(download_dir, strategy, relaunch_exe, relaunch_argv);
}

// 立刻装并重启（electron 的 quitAndInstall）。参数顺序与 electron 一致，但语义按本模块的
// 平台可承诺范围收窄：本函数总是走「现在就装＋装完拉起 relaunch_exe」，即 RelaunchNow 形态；
// ImmediateOnQuit／DeferredAtStartup 请直接用 UpdaterService::quit_and_install()。
// **成功不返回**；返回＝安装或重启没成，调用方可继续自己的退出流程。
// 前置同 relaunch：宿主须先释放单实例锁，否则新进程会误判为副实例。
inline std::expected<std::filesystem::path, UpdateError> quitAndInstall(
    const std::filesystem::path& package, ApplyStrategy& strategy,
    const std::filesystem::path& relaunch_exe = {}, const std::vector<std::string>& argv = {}) {
    auto applied = apply_update(package, strategy);
    if (!applied) {
        return std::unexpected(applied.error());
    }
    if (!relaunch_exe.empty()) {
        relaunch(relaunch_exe, argv);
    }
    return applied;
}

}  // namespace fns::updater::electron
