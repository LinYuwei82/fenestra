#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fns/updater/error.h"

namespace fns::updater {

// 落地策略：更新包「怎么装」由宿主注入，框架只提供各平台的通用实现。
// 接入外部安装方式（Sparkle、系统包管理器）＝自行实现本接口。
//
// 与 v1 的差别（裁决 A）：**没有任何默认分发重载**。装法是不可逆动作，框架不猜；
// 调用方必须显式交出一个策略对象。
class ApplyStrategy {
   public:
    virtual ~ApplyStrategy() = default;

    // 进入 apply 之前的同步闸门：返回 false＝中止本次安装（UpdateError::Cancelled）。
    // 可取消的用户确认与脏数据保存必须在这里做完——一旦进入 apply 就只能收尾。
    virtual bool pre_apply(const std::filesystem::path& package_path) {
        (void)package_path;
        return true;
    }

    // 返回值＝安装完成后的可执行入口／安装根路径；失败只返回错误码，不返回半成品路径。
    virtual std::expected<std::filesystem::path, UpdateError> apply(
        const std::filesystem::path& package_path) = 0;
};

// 绿色包：package 为已解包的目录，整树替换 install_root。
// 旧树保留为 `<install_root>.old`，暂存目录为 `<install_root>.new`；
// 两次 rename 任一失败都回滚旧树，不留「应用消失」的中间态。
std::unique_ptr<ApplyStrategy> make_green_tree_strategy(std::filesystem::path install_root);

struct NsisOptions {
    // 传给安装器的静默参数，原样透传（不逐参数重引号）；含空格的路径参数由调用方自行加引号。
    std::string silent_args = "/S";
    // 装后校验目标（M-A）：为空时即使安装器退出 0 也判 ApplyVerifyFailed——
    // 「rc==0 就算成功」不是安装成功的证据。
    std::filesystem::path installed_path;
    // 版本回读目标；空＝installed_path 自身（该形态下须指向 exe 文件）。
    std::filesystem::path installed_exe;
    // 期望版本（规范三段串）；空＝仅做存在性校验（M-C）。
    std::string expected_version;
    // 等待安装器退出的上限；0＝不限时（由上层命令超时／取消兜底）。
    std::chrono::milliseconds wait_timeout{0};
    // 运行器：返回进程退出码。注入后不走默认执行路径（用例用桩，不真跑安装器）。
    std::function<int(const std::string& command)> runner;
    // 版本回读缝：空时 Windows 用 VerQueryValueW 的 FileVersion；
    // 其他平台无默认回读能力 ⇒ expected_version 非空且未注入即 ApplyVerifyFailed。
    std::function<std::expected<std::string, UpdateError>(const std::filesystem::path& exe)>
        version_probe;
};

// Windows NSIS 静默安装：真进程执行 `<package> <silent_args>`，退出码为 0 后再做装后校验
// （M-A～M-E，见 apply_verify.cpp），全部通过才返回 installed_path。
// 非 Windows 且未注入 runner＝ApplyUnsupported。
std::unique_ptr<ApplyStrategy> make_nsis_strategy(NsisOptions options = {});

// macOS：包为含 .app bundle 的 zip，按当前可执行文件定位 bundle 后交换。
// 解包走 posix_spawn 直调 /usr/bin/ditto（不经 shell，保留签名资源），非 macOS＝ApplyUnsupported。
std::unique_ptr<ApplyStrategy> make_app_bundle_strategy();

// Linux AppImage：经 APPIMAGE 环境变量定位自身并原地替换；变量缺失＝ApplyUnsupported。
std::unique_ptr<ApplyStrategy> make_appimage_strategy();

// 用指定策略落地更新包。pre_apply 否决＝Cancelled 且完全不进入 apply；策略的错误码原样返回。
std::expected<std::filesystem::path, UpdateError> apply_update(
    const std::filesystem::path& package_path, ApplyStrategy& strategy);

// 以指定参数重启应用，argv 不含 argv[0]（框架补 exe）。
// POSIX＝execv 替换当前映像；Windows＝CreateProcessW 拉起新进程后 ExitProcess。
// **成功一律不返回**，返回即失败（false），调用方可继续走自己的退出路径。
// 调用前宿主须先让出单实例锁（Windows 必须，否则新进程撞存活互斥体误判为副实例）。
bool relaunch(const std::filesystem::path& executable, const std::vector<std::string>& argv);

}  // namespace fns::updater
