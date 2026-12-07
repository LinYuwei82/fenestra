#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "fns/updater/channel.h"
#include "fns/updater/keyring.h"
#include "fns/updater/version.h"

namespace fns::updater {

// 安装在哪儿一刻发生。默认档与平台可承诺范围见 docs/updater-v2-rebuild-plan.md §11.1
// 与 README 自动更新章（Linux 的会话结束／SIGTERM 只收得到最终通知，故只有
// DeferredAtStartup 三平台都能兑现）。
enum class InstallPolicy {
    DeferredAtStartup,  // 退出不装；下次启动早期补装后重启一次（默认）
    ImmediateOnQuit,    // 退出前装完再正常退出（macOS／Windows 可承诺）
    RelaunchNow,        // 装完直接重启；宿主需先让出单实例锁
};

// 更新模块的配置。首轮把高副作用行为一律关闭（Q2 裁决）：不轮询、不自动下载。
struct UpdaterOptions {
    std::string feed_url;  // 签名信封地址
    std::string product;   // 清单 product 字段比对值；空＝不按产品名收窄
    ReleaseChannel channel = ReleaseChannel::Stable;
    std::optional<Version> current_version;
    std::string download_dir = "updates";  // 下载与续传中间件所在目录
    std::string state_path = "updates/state.json";  // 防重放游标落盘位置
    Keyring keyring;  // 至少登记一把 Manifest 用途公钥，否则一律 KeyNotFound
    InstallPolicy install_policy = InstallPolicy::DeferredAtStartup;
    bool auto_download = false;
    std::chrono::seconds poll_interval{0};  // 0＝不轮询
};

}  // namespace fns::updater
