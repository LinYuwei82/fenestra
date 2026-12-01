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
    host->path_ = options.plugin;
    return host;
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
        CommandDescriptor descriptor;
        descriptor.name = command.name;
        descriptor.capability = command.capability;
        descriptor.exec_on = ExecOn::Worker;
        descriptor.timeout_ms = handle_->options.attach.command_timeout_ms;
        descriptor.serial = handle_->options.attach.serial;
        auto handle = handle_;
        std::string name = command.name;
        descriptor.handler = [handle, name](std::string_view payload) -> Result<std::string> {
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
        if (!commands.add(std::move(descriptor))) {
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

const std::vector<PluginCommandInfo>& PluginHostProcess::commands() const noexcept {
    return commands_;
}

const std::filesystem::path& PluginHostProcess::path() const noexcept { return path_; }

}  // namespace fns::kernel
