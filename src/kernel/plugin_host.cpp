#include "fns/kernel/plugin_host.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "plugin_host_internal.h"

namespace fns::kernel {

PluginHostProcess::PluginHostProcess(std::shared_ptr<Handle> handle) : handle_(std::move(handle)) {}

PluginHostProcess::~PluginHostProcess() {
    (void)detach();
    if (handle_) {
        handle_->close();
    }
}

std::unique_ptr<PluginHostProcess> PluginHostProcess::launch(const PluginHostOptions& options,
                                                             std::string& error) {
    auto impl = Impl::connect(options, error);
    if (!impl) {
        return nullptr;
    }
    auto handle = std::make_shared<Handle>();
    handle->options = options;
    handle->current = impl;

    std::unique_ptr<PluginHostProcess> host(new PluginHostProcess(std::move(handle)));
    host->commands_ = impl->commands_;
    host->plugin_name_ = impl->plugin_name_;
    host->plugin_version_ = impl->plugin_version_;
    host->plugin_abi_ = impl->plugin_abi_;
    host->path_ = options.plugin;
    return host;
}

CommandDescriptor PluginHostProcess::make_proxy_descriptor(std::shared_ptr<Handle> handle,
                                                           const PluginCommandInfo& command) {
    CommandDescriptor descriptor;
    descriptor.name = command.name;
    descriptor.capability = command.capability;
    descriptor.exec_on = ExecOn::Worker;
    descriptor.timeout_ms = handle->options.attach.command_timeout_ms;
    descriptor.serial = handle->options.attach.serial;
    std::string name = command.name;
    descriptor.handler = [handle = std::move(handle),
                          name = std::move(name)](std::string_view payload) -> Result<std::string> {
        auto impl = handle->acquire();
        if (!impl) {
            return std::unexpected(Status::Failed);
        }
        auto result = impl->invoke(name, payload);
        if (result.has_value()) {
            handle->note_success();
        }
        return result;
    };
    return descriptor;
}

bool PluginHostProcess::attach(CommandRegistry& commands, std::string& error) {
    if (!handle_) {
        error = "plugin host is not running";
        return false;
    }
    if (registry_ != nullptr) {
        error = "plugin host already attached";
        return false;
    }
    std::vector<std::string> added;
    for (const auto& command : commands_) {
        if (!commands.add(make_proxy_descriptor(handle_, command))) {
            for (const std::string& registered : added) {
                (void)commands.remove(registered);
            }
            error = "command already registered: " + command.name;
            return false;
        }
        added.push_back(command.name);
    }
    registered_names_ = std::move(added);
    registry_ = &commands;
    return true;
}

bool PluginHostProcess::detach() {
    if (registry_ == nullptr) {
        return false;
    }
    for (const std::string& name : registered_names_) {
        (void)registry_->remove(name);
    }
    registered_names_.clear();
    registry_ = nullptr;
    return true;
}

bool PluginHostProcess::reload(const std::filesystem::path& plugin, std::string& error) {
    if (!handle_) {
        error = "plugin host is not running";
        return false;
    }
    PluginSignatureOptions signature;
    {
        std::lock_guard lock(handle_->mutex);
        signature = handle_->options.signature;
    }
    return reload(plugin, signature, error);
}

bool PluginHostProcess::reload(const std::filesystem::path& plugin,
                               const PluginSignatureOptions& signature, std::string& error) {
    if (!handle_) {
        error = "plugin host is not running";
        return false;
    }
    const std::filesystem::path old_path = path_;
    PluginSignatureOptions old_signature;
    {
        std::lock_guard lock(handle_->mutex);
        old_signature = handle_->options.signature;
    }

    PluginHostLoadResult result;
    if (!handle_->reload(plugin, signature, error, result)) {
        return false;
    }
    if (!apply_load_result(result, plugin, error)) {
        // 代理命令冲突时尽力把宿主恢复到旧插件，保持两侧一致。
        std::string rollback_error;
        PluginHostLoadResult ignored;
        (void)handle_->reload(old_path, old_signature, rollback_error, ignored);
        return false;
    }
    return true;
}

bool PluginHostProcess::install_update(const std::filesystem::path& source, std::string& error) {
    if (!handle_) {
        error = "plugin host is not running";
        return false;
    }
    PluginSignatureOptions signature;
    {
        std::lock_guard lock(handle_->mutex);
        signature = handle_->options.signature;
    }
    return install_update(source, signature, error);
}

bool PluginHostProcess::install_update(const std::filesystem::path& source,
                                       const PluginSignatureOptions& signature,
                                       std::string& error) {
    if (!handle_) {
        error = "plugin host is not running";
        return false;
    }
    PluginHostLoadResult result;
    if (!handle_->install_update(source, signature, error, result)) {
        return false;
    }
    return apply_load_result(result, path_, error);
}

// 用新的加载结果替换代理命令；失败时恢复旧代理且不修改元信息。
bool PluginHostProcess::apply_load_result(PluginHostLoadResult& result,
                                          const std::filesystem::path& plugin_path,
                                          std::string& error) {
    if (registry_ != nullptr) {
        std::vector<CommandDescriptor> old_descriptors;
        old_descriptors.reserve(registered_names_.size());
        for (const std::string& name : registered_names_) {
            if (const CommandDescriptor* descriptor = registry_->find(name)) {
                old_descriptors.push_back(*descriptor);
            }
        }
        for (const std::string& name : registered_names_) {
            (void)registry_->remove(name);
        }
        std::vector<std::string> added;
        std::string add_error;
        for (const PluginCommandInfo& command : result.commands) {
            if (!registry_->add(make_proxy_descriptor(handle_, command))) {
                add_error = "command already registered: " + command.name;
                break;
            }
            added.push_back(command.name);
        }
        if (!add_error.empty()) {
            for (const std::string& name : added) {
                (void)registry_->remove(name);
            }
            for (CommandDescriptor& descriptor : old_descriptors) {
                (void)registry_->add(std::move(descriptor));
            }
            error = add_error;
            return false;
        }
        registered_names_ = std::move(added);
    }

    commands_ = std::move(result.commands);
    plugin_name_ = std::move(result.name);
    plugin_version_ = std::move(result.version);
    plugin_abi_ = result.abi;
    path_ = plugin_path;
    return true;
}

bool PluginHostProcess::alive() const noexcept {
    if (!handle_) {
        return false;
    }
    std::lock_guard lock(handle_->mutex);
    return handle_->current && handle_->current->alive();
}

bool PluginHostProcess::healthy() const noexcept {
    if (!handle_) {
        return false;
    }
    std::lock_guard lock(handle_->mutex);
    return handle_->current != nullptr && handle_->current->healthy();
}

bool PluginHostProcess::degraded() const noexcept {
    if (!handle_) {
        return true;
    }
    std::lock_guard lock(handle_->mutex);
    return handle_->degraded || handle_->closed;
}

int PluginHostProcess::restart_count() const noexcept {
    if (!handle_) {
        return 0;
    }
    std::lock_guard lock(handle_->mutex);
    return handle_->total_restarts;
}

void PluginHostProcess::kill() {
    if (!handle_) {
        return;
    }
    std::lock_guard lock(handle_->mutex);
    if (handle_->current) {
        handle_->current->kill();
    }
}

std::optional<PluginHostLoadResult> PluginHostProcess::Impl::reload_plugin(
    const PluginHostLoadRequest& load, std::string& error) {
    if (!alive_.load()) {
        error = "plugin host is not running";
        return std::nullopt;
    }
    const auto reply = request(ipc::FrameType::Invoke, kPluginHostReloadMethod,
                               encode_plugin_load(load), reload_timeout_ms_);
    if (!reply) {
        error = "plugin host reload request failed";
        return std::nullopt;
    }
    if (reply->type != ipc::FrameType::Response) {
        error = reply->payload;
        return std::nullopt;
    }
    auto loaded = parse_plugin_load_result(reply->payload);
    if (!loaded) {
        error = "invalid reload response from plugin host";
        return std::nullopt;
    }
    commands_ = loaded->commands;
    plugin_name_ = loaded->name;
    plugin_version_ = loaded->version;
    plugin_abi_ = loaded->abi;
    return loaded;
}

std::optional<PluginHostLoadResult> PluginHostProcess::Impl::install_update(
    const PluginHostInstallRequest& install, std::string& error) {
    if (!alive_.load()) {
        error = "plugin host is not running";
        return std::nullopt;
    }
    const auto reply = request(ipc::FrameType::Invoke, kPluginHostInstallMethod,
                               encode_plugin_install(install), reload_timeout_ms_);
    if (!reply) {
        error = "plugin host install request failed";
        return std::nullopt;
    }
    if (reply->type != ipc::FrameType::Response) {
        error = reply->payload;
        return std::nullopt;
    }
    auto loaded = parse_plugin_load_result(reply->payload);
    if (!loaded) {
        error = "invalid install response from plugin host";
        return std::nullopt;
    }
    commands_ = loaded->commands;
    plugin_name_ = loaded->name;
    plugin_version_ = loaded->version;
    plugin_abi_ = loaded->abi;
    return loaded;
}

const std::vector<PluginCommandInfo>& PluginHostProcess::commands() const noexcept {
    return commands_;
}

const std::filesystem::path& PluginHostProcess::path() const noexcept { return path_; }

const std::string& PluginHostProcess::plugin_name() const noexcept { return plugin_name_; }

const std::string& PluginHostProcess::plugin_version() const noexcept { return plugin_version_; }

std::uint32_t PluginHostProcess::plugin_abi() const noexcept { return plugin_abi_; }

}  // namespace fns::kernel
