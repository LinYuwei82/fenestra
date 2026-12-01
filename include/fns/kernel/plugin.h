#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "fns/kernel/command.h"

#if defined(_WIN32)
#define FNS_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#else
#define FNS_PLUGIN_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace fns::kernel {

inline constexpr std::uint32_t kPluginAbiVersion = 1;

// 宿主回调表：纯 C 结构，避免跨模块 C++ ABI 依赖。
struct PluginHost {
    void* user = nullptr;
    // 注册命令：成功返回 0；handler 返回的指针需在下次调用前保持有效。
    int (*register_command)(void* user, const char* name, const char* capability,
                            const char* (*handler)(const char* payload, std::size_t size,
                                                   void* user)) = nullptr;
};

// 插件入口：abi_version 与宿主不一致时必须拒绝加载。
using PluginEntry = int (*)(std::uint32_t abi_version, const PluginHost* host);

// 插件注册成功后的命令信息：名称与 capability 供宿主进程回传给主进程。
struct PluginCommand {
    std::string name;
    std::string capability;
};

// 插件命令的调度参数：Worker 执行，超时由 CommandExecutor 丢弃结果并释放。
// 定义在命名空间作用域而非 Plugin 内部：GCC 不允许嵌套类型的默认成员初始化器
// 在其外层类尚未完成时被默认实参使用（Plugin::AttachOptions = {} 会编译失败）。
struct PluginAttachOptions {
    int command_timeout_ms = 30000;
    bool serial = false;
};

// 已加载插件；析构时先摘除已注册命令再卸载动态库，避免悬空调用。
class Plugin {
   public:
    using AttachOptions = PluginAttachOptions;

    ~Plugin();

    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;

    // 打开动态库并解析入口符号；失败返回 nullptr 并填充 error。
    static std::unique_ptr<Plugin> open(const std::filesystem::path& path, std::string& error);

    // 调用插件入口把命令注册进注册表；空名、空 capability、重复注册或入口失败返回 false。
    bool attach(CommandRegistry& commands, std::string& error, AttachOptions options = {});

    // 摘除该插件注册的全部命令；未附加返回 false。
    bool detach();

    bool attached() const noexcept;
    const std::filesystem::path& path() const noexcept;

    // 已注册命令的名称与 capability；未附加时为空。
    const std::vector<PluginCommand>& registered_commands() const noexcept;

   private:
    Plugin(std::filesystem::path path, void* handle, PluginEntry entry);

    std::filesystem::path path_;
    void* handle_ = nullptr;
    PluginEntry entry_ = nullptr;
    bool attached_ = false;
    CommandRegistry* attached_registry_ = nullptr;
    std::vector<std::string> registered_names_;
    std::vector<PluginCommand> registered_commands_;
};

}  // namespace fns::kernel
