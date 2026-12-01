#pragma once

#include <memory>
#include <string>

#include "fns/kernel/command.h"
#include "fns/kernel/plugin.h"
#include "fns/kernel/plugin_protocol.h"

namespace fns::kernel::host_detail {

// 已通过校验的插件槽位：插件、独立注册表与回传主进程的元信息。
struct LoadedPluginSlot {
    std::unique_ptr<Plugin> plugin;
    std::unique_ptr<CommandRegistry> registry;
    PluginHostLoadResult result;
};

// 验签 → 校验清单 → dlopen → 注册到独立注册表；任一步失败都不触碰当前插件。
bool prepare_plugin_slot(const PluginHostLoadRequest& request, LoadedPluginSlot& slot,
                         std::string& error);

}  // namespace fns::kernel::host_detail
