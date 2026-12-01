#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/plugin.h"
#include "fns/kernel/plugin_protocol.h"

namespace fns::kernel {

// 独立插件宿主进程的启动参数。宿主可执行文件与插件路径都由调用方显式提供。
struct PluginHostOptions {
    std::filesystem::path executable;
    std::filesystem::path plugin;
    // 代理命令的调度参数：Worker 执行、超时与同名串行语义与同进程插件一致。
    Plugin::AttachOptions attach;
    // 拉起宿主、握手与加载插件的总超时。
    std::chrono::milliseconds startup_timeout{5000};
};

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

    // 宿主进程是否仍可用；崩溃或关闭后为 false。
    bool alive() const noexcept;

    // 立即终止宿主进程，用于诊断与测试。
    void kill();

    const std::vector<PluginCommandInfo>& commands() const noexcept;
    const std::filesystem::path& path() const noexcept;

   private:
    struct Impl;
    explicit PluginHostProcess(std::shared_ptr<Impl> impl);

    std::shared_ptr<Impl> impl_;
    CommandRegistry* registry_ = nullptr;
    std::vector<std::string> registered_names_;
    std::vector<PluginCommandInfo> commands_;
    std::filesystem::path path_;
};

}  // namespace fns::kernel
