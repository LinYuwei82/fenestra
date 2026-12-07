#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fns/updater_back/error.h"

namespace fns::updater_back {

// 应用策略：更新包如何「落地」由调用方注入，框架只提供通用实现。
// 应用可自行实现该接口接入 Sparkle、系统包管理器等外部安装方式。
class ApplyStrategy {
   public:
    virtual ~ApplyStrategy() = default;
    // 进入 apply 前的同步回调（external-events.md §13.2）：返回 false 中止本次
    // apply（UpdateError::Cancelled）。可取消的用户确认与 dirty 保存必须在此
    // 完成——进入 apply 之后只能收尾。默认放行，存量策略零改动。
    virtual bool pre_apply(const std::filesystem::path& package_path) {
        (void)package_path;
        return true;
    }
    virtual std::expected<std::filesystem::path, UpdateError> apply(
        const std::filesystem::path& package_path) = 0;
};

// 绿色包：package_path 为解包后的目录，整树替换 install_root；
// 旧目录保留为 `<install_root>.old`，暂存目录为 `<install_root>.new`。
std::unique_ptr<ApplyStrategy> make_green_tree_strategy(std::filesystem::path install_root);

struct NsisOptions {
    // 传给安装器的静默参数；默认 NSIS 的 "/S"。原样透传（不逐参数重引号），
    // 含空格的路径参数（如 /D=...）由调用方自行加引号。
    std::string silent_args = "/S";
    // 安装结果路径：成功判定的必要条件（M-A）——为空时即使安装器退出 0 也按
    // ApplyVerifyFailed 处理，不再返回安装包自身路径（fenestra#17 契约收紧）。
    std::filesystem::path installed_path;
    // 版本回读目标；空 = installed_path 自身（该形态下须指向 exe 文件）。
    std::filesystem::path installed_exe;
    // 期望版本（规范三段串，应用层传 format(info.version)）；空 = 仅存在性校验。
    std::string expected_version;
    // 默认执行路径等待安装器退出的上限；0 表示不限时（应用层命令超时/取消兜底）。
    std::chrono::milliseconds wait_timeout{0};
    // 命令运行器：返回进程退出码。为空时 Windows 走默认执行路径——非 .exe 或
    // PE 判定失败确定性拒绝（NotExecutable），随后 CreateProcessW 同步等进程
    // 退出取真退出码（杜绝经 shell 的关联程序打开假成功，fenestra#17）；
    // 其他平台返回 ApplyUnsupported；测试可注入而不真正执行安装器。
    std::function<int(const std::string& command)> runner;
    // 版本回读缝：空时 Windows 用 VerQueryValueW FileVersion，其他平台无法
    // 默认回读（expected_version 非空且未注入 → ApplyVerifyFailed）。
    std::function<std::expected<std::string, UpdateError>(const std::filesystem::path& exe)>
        version_probe;
};

// Windows NSIS 静默安装：以真进程执行 `<package> <silent_args>`，装后校验
// （存在性＋版本回读，见 NsisOptions）通过才判成功并返回 installed_path。
std::unique_ptr<ApplyStrategy> make_nsis_strategy(NsisOptions options = {});

// macOS：包为含 .app bundle 的 zip，按当前可执行文件定位 bundle 后交换。
// 非 macOS 平台调用 apply 返回 ApplyUnsupported。
std::unique_ptr<ApplyStrategy> make_app_bundle_strategy();

// Linux：经 APPIMAGE 环境变量定位自身并原地替换。
// 非 Linux AppImage 形态调用 apply 返回 ApplyUnsupported。
std::unique_ptr<ApplyStrategy> make_appimage_strategy();

// 用调用方指定的策略落地更新包；返回值与错误由策略决定。
std::expected<std::filesystem::path, UpdateError> apply_update(
    const std::filesystem::path& package_path, ApplyStrategy& strategy);

// 兼容旧接口：按平台自动选择（Linux AppImage / macOS .app / Windows ApplyUnsupported）。
// 默认分发仅为兼容旧调用方；新代码必须显式传入 ApplyStrategy。
[[deprecated("use ApplyStrategy: apply_update(package, strategy)")]]
std::expected<std::filesystem::path, UpdateError> apply_update(
    const std::filesystem::path& package_path);

// 以可执行文件路径重启应用，并保留启动参数（external-events.md §13.1）。
// argv 不含 argv[0]，框架补 exe；POSIX 用 execv 替换当前进程映像（成功不返回，
// macOS 传 bundle 内 Contents/MacOS 下的可执行文件），Windows 用 CreateProcessW
// 拉起新进程后 ExitProcess 终止本进程（成功同样不返回）。失败返回 false，
// 调用方继续。调用前应用应先 Runtime::release_single_instance() 让位
// （Windows 必须，否则新进程撞存活互斥体误判 Secondary；POSIX 统一口径）。
bool relaunch(const std::filesystem::path& executable, const std::vector<std::string>& argv);

// 兼容旧接口：丢重启参数（execv 空 argv）。新代码必须用带 argv 重载。
[[deprecated("use relaunch(executable, argv): the single-arg form drops restart argv")]]
bool relaunch(const std::filesystem::path& executable);

}  // namespace fns::updater_back
