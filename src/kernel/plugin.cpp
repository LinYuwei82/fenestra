#include "fns/kernel/plugin.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

// 注册上下文：宿主回调只拿到 void*，这里携带注册表、调度参数与已注册命令名。
struct RegistrationContext {
    CommandRegistry* registry = nullptr;
    Plugin::AttachOptions options;
    std::vector<std::string>* names = nullptr;
    bool rejected = false;
    std::string error;
};

// 宿主注册回调：把插件提供的 C 函数包装成 Worker 命令。
// 名称、capability 与处理器缺一不可；capability 为空即拒绝，杜绝公开命令漏洞。
int host_register_command(void* user, const char* name, const char* capability,
                          const char* (*handler)(const char*, std::size_t, void*)) {
    auto* context = static_cast<RegistrationContext*>(user);
    if (context == nullptr || context->registry == nullptr || context->names == nullptr) {
        return 1;
    }
    if (name == nullptr || *name == '\0') {
        context->rejected = true;
        context->error = "插件命令缺少名称";
        return 1;
    }
    if (capability == nullptr || *capability == '\0') {
        context->rejected = true;
        context->error = std::string("插件命令 ") + name + " 缺少 capability";
        return 1;
    }
    if (handler == nullptr) {
        context->rejected = true;
        context->error = std::string("插件命令 ") + name + " 缺少处理器";
        return 1;
    }

    CommandDescriptor descriptor;
    descriptor.name = name;
    descriptor.capability = capability;
    // 插件调用可能阻塞：放到工作线程，超时由 CommandExecutor 丢弃结果并释放。
    descriptor.exec_on = ExecOn::Worker;
    descriptor.timeout_ms = context->options.command_timeout_ms;
    descriptor.serial = context->options.serial;
    descriptor.handler = [handler](std::string_view payload) -> Result<std::string> {
        const char* result = handler(payload.data(), payload.size(), nullptr);
        if (result == nullptr) {
            return std::unexpected(Status::Failed);
        }
        return std::string(result);
    };
    if (!context->registry->add(std::move(descriptor))) {
        context->rejected = true;
        context->error = std::string("插件命令 ") + name + " 注册失败（重名或无效）";
        return 1;
    }
    context->names->push_back(name);
    return 0;
}

}  // namespace

Plugin::Plugin(std::filesystem::path path, void* handle, PluginEntry entry)
    : path_(std::move(path)), handle_(handle), entry_(entry) {}

Plugin::~Plugin() {
    // 先摘除注册命令，再卸载动态库，避免注册表残留指向已卸载代码的处理器。
    (void)detach();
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

bool Plugin::attach(CommandRegistry& commands, std::string& error, AttachOptions options) {
    if (entry_ == nullptr) {
        error = "plugin has no entry";
        return false;
    }
    if (attached_) {
        error = "plugin already attached";
        return false;
    }
    RegistrationContext context;
    context.registry = &commands;
    context.options = options;
    context.names = &registered_names_;
    PluginHost host;
    host.user = &context;
    host.register_command = &host_register_command;
    if (entry_(kPluginAbiVersion, &host) != 0 || context.rejected) {
        // 回滚本次已注册的命令，避免半附加状态。
        for (const std::string& name : registered_names_) {
            (void)commands.remove(name);
        }
        registered_names_.clear();
        registered_commands_.clear();
        error = context.error.empty() ? "plugin entry rejected host" : context.error;
        return false;
    }
    // 命令清单用于独立进程宿主把名称与 capability 回传主进程。
    registered_commands_.clear();
    registered_commands_.reserve(registered_names_.size());
    for (const std::string& name : registered_names_) {
        if (const CommandDescriptor* descriptor = commands.find(name); descriptor != nullptr) {
            registered_commands_.push_back({descriptor->name, descriptor->capability});
        }
    }
    attached_ = true;
    attached_registry_ = &commands;
    return true;
}

bool Plugin::detach() {
    if (!attached_ || attached_registry_ == nullptr) {
        return false;
    }
    for (const std::string& name : registered_names_) {
        (void)attached_registry_->remove(name);
    }
    registered_names_.clear();
    registered_commands_.clear();
    attached_registry_ = nullptr;
    attached_ = false;
    return true;
}

bool Plugin::attached() const noexcept { return attached_; }

const std::filesystem::path& Plugin::path() const noexcept { return path_; }

const std::vector<PluginCommand>& Plugin::registered_commands() const noexcept {
    return registered_commands_;
}

}  // namespace fns::kernel
