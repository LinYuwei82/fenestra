#pragma once

#include <memory>

#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
#include "fns/kernel/plugin.h"
#include "kernel/plugin_host_io.h"
#include "kernel/plugin_host_transport.h"

namespace fns::kernel::host_detail {

// 单插件宿主：握手、加载、热重载、磁盘安装与命令转发。
class PluginHostServer {
   public:
    PluginHostServer(detail::HostTransport& transport, int heartbeat_ms);
    ~PluginHostServer();

    PluginHostServer(const PluginHostServer&) = delete;
    PluginHostServer& operator=(const PluginHostServer&) = delete;

    int run();

   private:
    struct Writer;

    bool handle(const detail::OwnedFrame& frame);
    bool handle_hello(const detail::OwnedFrame& frame);
    bool handle_invoke(const detail::OwnedFrame& frame);
    bool handle_load(const detail::OwnedFrame& frame);
    bool handle_reload(const detail::OwnedFrame& frame);
    bool handle_install(const detail::OwnedFrame& frame);
    void send_outcome(std::uint32_t id, CommandState state, std::string_view outcome);

    detail::HostTransport& transport_;
    std::unique_ptr<Writer> writer_;
    detail::FrameReader reader_;
    std::unique_ptr<CommandRegistry> registry_;
    CommandExecutor executor_{2};
    std::unique_ptr<Plugin> plugin_;
    int heartbeat_ms_ = 0;
    bool ready_ = false;
};

}  // namespace fns::kernel::host_detail
