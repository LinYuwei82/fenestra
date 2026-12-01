#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/plugin.h"
#include "fns/kernel/plugin_protocol.h"
#include "fns/kernel/plugin_signature.h"

namespace fns::kernel {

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

    // 宿主进程是否仍可用；崩溃或关闭后为 false，下一次调用会尝试重建。
    bool alive() const noexcept;

    // 连续重建次数超过 max_restarts 后进入降级状态，代理调用固定失败。
    bool degraded() const noexcept;
    // 累计重建次数（成功调用会把“连续崩溃”计数清零，但不影响该值）。
    int restart_count() const noexcept;

    // 立即终止宿主进程，用于诊断与测试。
    void kill();

    const std::vector<PluginCommandInfo>& commands() const noexcept;
    const std::filesystem::path& path() const noexcept;

   private:
    struct Impl;
    struct Handle;
    explicit PluginHostProcess(std::shared_ptr<Handle> handle);

    std::shared_ptr<Handle> handle_;
    CommandRegistry* registry_ = nullptr;
    std::vector<std::string> registered_names_;
    std::vector<PluginCommandInfo> commands_;
    std::filesystem::path path_;
};

}  // namespace fns::kernel
