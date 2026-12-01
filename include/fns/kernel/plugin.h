#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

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

// 已加载插件；析构时卸载动态库。
class Plugin {
   public:
    ~Plugin();

    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;

    // 打开动态库并解析入口符号；失败返回 nullptr 并填充 error。
    static std::unique_ptr<Plugin> open(const std::filesystem::path& path, std::string& error);

    // 调用插件入口把命令注册进注册表；重复调用或入口失败返回 false。
    bool attach(CommandRegistry& commands, std::string& error);

    bool attached() const noexcept;
    const std::filesystem::path& path() const noexcept;

   private:
    Plugin(std::filesystem::path path, void* handle, PluginEntry entry);

    std::filesystem::path path_;
    void* handle_ = nullptr;
    PluginEntry entry_ = nullptr;
    bool attached_ = false;
};

}  // namespace fns::kernel
