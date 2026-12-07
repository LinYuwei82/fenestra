#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "fns/updater/channel.h"
#include "fns/updater/http.h"
#include "fns/updater/keyring.h"
#include "fns/updater/version.h"

namespace fns::updater {

// 安装在哪儿一刻发生。默认档与平台可承诺范围见 docs/updater-v2-rebuild-plan.md §11.1
// 与 README 自动更新章（Linux 的会话结束／SIGTERM 只收得到最终通知，故只有
// DeferredAtStartup 三平台都能兑现）。
//
// 与 electron 的语义对应（迁移口径，详见 electron_compat.h）：
//   DeferredAtStartup ≙ 「下载完不动手，下次启动再装」（electron 的 onNextLaunch 姿势）
//   ImmediateOnQuit   ≙ 「退出前装完」
//   RelaunchNow       ≙ quitAndInstall() 即刻重启
enum class InstallPolicy {
    DeferredAtStartup,  // 退出不装；下次启动早期补装后重启一次（默认）
    ImmediateOnQuit,    // 退出前装完再正常退出（macOS／Windows 可承诺）
    RelaunchNow,        // 装完直接重启；宿主需先让出单实例锁
};

// 信任档位。两档共享同一条「取清单 → 读身份 → 判定 → 才推进游标」的顺序，差别只在
// 「作者性证据由谁提供」：
//   • High：清单必须是 Ed25519 签名信封，且**对 payload 原始字节**验签通过之后才允许读任何
//     清单字段。keyring 为空＝KeyNotFound，没有裸公钥兜底。明文 HTTP 可接受（内容已被签名钉死）。
//   • Simple：允许「无签名的清单体」，代价是作者性证据改由传输层与包体自身提供——三条同时成立
//     才放行：① 清单地址与产物地址一律 HTTPS（否则 InsecureTransport）；② 包体 SHA-512 摘要
//     与清单逐字节相符（两档同规）；③ 安装包在进入安装器之前通过操作系统签名核验
//     （Windows Authenticode／macOS codesign；不支持核验的形态按 verify_package_signature 的
//     判定表处置）。安全水位与 electron-updater 持平；High 提供 electron 没有的清单防篡改能力。
// 两档共有的硬规则（不是 Simple 的例外）：**只要清单带签名，就必须验签**。Simple 只多接受
// 「完全不带签名」这一种形态，绝不把「带签名但验不过」降级为放行。
enum class SecurityLevel {
    Simple,  // 默认：面向「先跑通」的接入方，零凭据即可用
    High,    // 自建信任根／私有分发：清单签名先于一切字段生效
};

// 更新模块的配置。首轮把高副作用行为一律关闭（Q2 裁决）：不轮询、不自动下载。
struct UpdaterOptions {
    std::string feed_url;  // 清单地址：High＝签名信封，Simple＝信封或裸清单体
    std::string product;   // 清单 product 字段比对值；空＝不按产品名收窄
    ReleaseChannel channel = ReleaseChannel::Stable;
    std::optional<Version> current_version;
    std::string download_dir = "updates";  // 下载与续传中间件所在目录
    std::string state_path = "updates/state.json";  // 防重放游标落盘位置
    // High 档必须至少登记一把 Manifest 用途公钥，否则一律 KeyNotFound；
    // Simple 档留空即按「无签名清单」处置，带签名的清单仍会用这里的密钥验签。
    Keyring keyring;
    InstallPolicy install_policy = InstallPolicy::DeferredAtStartup;
    bool auto_download = false;
    std::chrono::seconds poll_interval{0};  // 0＝不轮询
    // 开箱即用＝Simple：只要清单不带信封就走「HTTPS＋摘要＋包体签名」三条证据，接一条
    // electron 发布链无需配密钥。要清单本身也防篡改／防重放就把这里改成 High 并登记公钥。
    // Windows 侧的坑：自家发布物若未 Authenticode 签名，Simple 的第 ③ 条会拒装自家包——
    // 要么补 FNS_ATS_*／FNS_SIGN_PFX_* 凭据重新签名，要么这里显式设 High＋登记清单公钥。
    SecurityLevel security_level = SecurityLevel::Simple;
    // 清单与包体请求都附带的静态请求头（鉴权用 Simple 档跑私有源时的最省写法）。
    std::vector<HttpHeaderEntry> headers;
    // 需要逐次计算凭据（签名 URL／短期 token）时用它；空＝不追加动态头。
    AuthChallenge auth;
};

}  // namespace fns::updater
