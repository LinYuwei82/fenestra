#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/plugin.h"
#include "fns/kernel/plugin_protocol.h"
#include "fns/kernel/plugin_signature.h"

namespace fns::kernel {

// 宿主进程资源上限；0 表示不限制。Windows 由父进程 Job Object 强制，
// POSIX 由宿主启动时 self rlimit 强制。
struct PluginHostLimits {
    int max_memory_mb = 0;
    int max_cpu_seconds = 0;
};

// 独立插件宿主进程的启动参数。宿主可执行文件与插件路径都由调用方显式提供。
struct PluginHostOptions {
    std::filesystem::path executable;
    std::filesystem::path plugin;
    // 代理命令的调度参数：Worker 执行、超时与同名串行语义与同进程插件一致。
    Plugin::AttachOptions attach;
    // 拉起宿主、握手与加载插件的总超时。
    std::chrono::milliseconds startup_timeout{5000};
    // 连续崩溃后最多重建宿主的次数；0 表示不重建。一次成功调用后计数清零。
    int max_restarts = 1;
    // 宿主在加载插件前按此策略验签；默认兼容未签名插件。
    PluginSignatureOptions signature;
    // 宿主资源上限。
    PluginHostLimits limits;
    // 宿主日志落盘路径（JSON Lines）；为空时宿主只写 stderr。
    std::filesystem::path log_path;
    // 宿主心跳间隔；0 关闭。主进程超过 3 个周期未收到心跳视为不健康。
    std::chrono::milliseconds heartbeat_interval{5000};
};

// 在应用可执行文件同目录查找宿主程序（Windows 为 fns_plugin_host.exe）。
// 未找到返回空路径；调用方可将结果填入 PluginHostOptions::executable。
std::filesystem::path default_plugin_host_path(const std::filesystem::path& app_executable);

// 插件宿主客户端：一个实例对应一个宿主进程与一个插件。
//
// 生命周期：launch() 拉起宿主并完成握手与插件加载；attach() 把插件命令注册为
// ExecOn::Worker 代理；析构时依次关闭通道、等待宿主退出并摘除代理命令。
// 宿主崩溃时 alive() 变为 false，所有挂起与后续代理调用返回 Status::Failed，
// 主进程本身不受影响。
class PluginHostProcess {
   public:
    ~PluginHostProcess();

    PluginHostProcess(const PluginHostProcess&) = delete;
    PluginHostProcess& operator=(const PluginHostProcess&) = delete;

    // 拉起宿主、握手并加载插件；失败返回 nullptr 并填充 error。
    static std::unique_ptr<PluginHostProcess> launch(const PluginHostOptions& options,
                                                     std::string& error);

    // 注册代理命令；重复 attach 或命令重名时返回 false 并回滚。
    bool attach(CommandRegistry& commands, std::string& error);

    // 摘除代理命令；未附加返回 false。
    bool detach();

    // 原地热重载插件，签名策略沿用 launch 时配置。
    // 宿主演签、加载、注册全部成功才替换旧插件；失败保留旧插件并回错。
    bool reload(const std::filesystem::path& plugin, std::string& error);
    // 同时更新签名策略（如轮换公钥）。
    bool reload(const std::filesystem::path& plugin, const PluginSignatureOptions& signature,
                std::string& error);

    // 磁盘级安装更新：验签后原子替换当前插件文件（含 .sig/.manifest）并重新加载。
    // 加载失败时宿主回滚磁盘文件并恢复旧插件。
    bool install_update(const std::filesystem::path& source, std::string& error);
    bool install_update(const std::filesystem::path& source,
                        const PluginSignatureOptions& signature, std::string& error);

    // 宿主进程是否仍可用；崩溃或关闭后为 false，下一次调用会尝试重建。
    bool alive() const noexcept;

    // 仅当进程存活且心跳未超时（3 个间隔）时为 true；未启用心跳时等价 alive()。
    bool healthy() const noexcept;

    // 连续重建次数超过 max_restarts 后进入降级状态，代理调用固定失败。
    bool degraded() const noexcept;
    // 累计重建次数（成功调用会把“连续崩溃”计数清零，但不影响该值）。
    int restart_count() const noexcept;

    // 立即终止宿主进程，用于诊断与测试。
    void kill();

    const std::vector<PluginCommandInfo>& commands() const noexcept;
    const std::filesystem::path& path() const noexcept;

    // 当前插件元信息；清单缺失时 name 为文件名、version 为空。
    const std::string& plugin_name() const noexcept;
    const std::string& plugin_version() const noexcept;
    std::uint32_t plugin_abi() const noexcept;

   private:
    struct Impl;
    struct Handle;
    explicit PluginHostProcess(std::shared_ptr<Handle> handle);

    static CommandDescriptor make_proxy_descriptor(std::shared_ptr<Handle> handle,
                                                   const PluginCommandInfo& command);
    // 用新的加载结果原子替换代理命令并更新元信息；失败不改动现有状态。
    bool apply_load_result(PluginHostLoadResult& result, const std::filesystem::path& plugin_path,
                           std::string& error);

    std::shared_ptr<Handle> handle_;
    CommandRegistry* registry_ = nullptr;
    std::vector<std::string> registered_names_;
    std::vector<PluginCommandInfo> commands_;
    std::filesystem::path path_;
    std::string plugin_name_;
    std::string plugin_version_;
    std::uint32_t plugin_abi_ = 0;
};

}  // namespace fns::kernel
