#include "fns/kernel/plugin.h"

#include <string>
#include <string_view>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstring>
#else
#include <dlfcn.h>
#endif

namespace fns::kernel {
namespace {

constexpr char kEntrySymbol[] = "fns_plugin_entry";

// 宿主注册回调：把插件提供的 C 函数包装成 CommandRegistry 处理器。
int host_register_command(void* user, const char* name, const char* capability,
                          const char* (*handler)(const char*, std::size_t, void*)) {
    if (user == nullptr || name == nullptr || handler == nullptr) {
        return 1;
    }
    auto* registry = static_cast<CommandRegistry*>(user);
    CommandDescriptor descriptor;
    descriptor.name = name;
    descriptor.capability = capability != nullptr ? capability : "";
    descriptor.exec_on = ExecOn::Main;
    descriptor.timeout_ms = 30000;
    descriptor.handler = [handler](std::string_view payload) -> Result<std::string> {
        const char* result = handler(payload.data(), payload.size(), nullptr);
        if (result == nullptr) {
            return std::unexpected(Status::Failed);
        }
        return std::string(result);
    };
    return registry->add(std::move(descriptor)) ? 0 : 1;
}

}  // namespace

Plugin::Plugin(std::filesystem::path path, void* handle, PluginEntry entry)
    : path_(std::move(path)), handle_(handle), entry_(entry) {}

Plugin::~Plugin() {
    if (handle_ == nullptr) {
        return;
    }
#if defined(_WIN32)
    (void)FreeLibrary(static_cast<HMODULE>(handle_));
#else
    (void)dlclose(handle_);
#endif
    handle_ = nullptr;
}

std::unique_ptr<Plugin> Plugin::open(const std::filesystem::path& path, std::string& error) {
#if defined(_WIN32)
    const std::wstring wide = path.wstring();
    HMODULE module = LoadLibraryW(wide.c_str());
    if (module == nullptr) {
        error = "cannot load " + path.string();
        return nullptr;
    }
    // FARPROC 不能直接 reinterpret_cast 成函数指针（MSVC C4191），按字节复制。
    FARPROC symbol = GetProcAddress(module, kEntrySymbol);
    PluginEntry entry = nullptr;
    if (symbol != nullptr) {
        static_assert(sizeof(entry) == sizeof(symbol), "function pointer size mismatch");
        std::memcpy(&entry, &symbol, sizeof(entry));
    }
    if (entry == nullptr) {
        (void)FreeLibrary(module);
        error = "missing " + std::string(kEntrySymbol);
        return nullptr;
    }
    return std::unique_ptr<Plugin>(new Plugin(path, static_cast<void*>(module), entry));
#else
    void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        const char* message = dlerror();
        error = message != nullptr ? message : "cannot load " + path.string();
        return nullptr;
    }
    const auto entry = reinterpret_cast<PluginEntry>(dlsym(handle, kEntrySymbol));
    if (entry == nullptr) {
        (void)dlclose(handle);
        error = "missing " + std::string(kEntrySymbol);
        return nullptr;
    }
    return std::unique_ptr<Plugin>(new Plugin(path, handle, entry));
#endif
}

bool Plugin::attach(CommandRegistry& commands, std::string& error) {
    if (entry_ == nullptr) {
        error = "plugin has no entry";
        return false;
    }
    if (attached_) {
        error = "plugin already attached";
        return false;
    }
    PluginHost host;
    host.user = &commands;
    host.register_command = &host_register_command;
    if (entry_(kPluginAbiVersion, &host) != 0) {
        error = "plugin entry rejected host";
        return false;
    }
    attached_ = true;
    return true;
}

bool Plugin::attached() const noexcept { return attached_; }

const std::filesystem::path& Plugin::path() const noexcept { return path_; }

}  // namespace fns::kernel
