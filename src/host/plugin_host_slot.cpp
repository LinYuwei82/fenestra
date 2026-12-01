#include "host/plugin_host_slot.h"

#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#include "fns/kernel/log.h"
#include "fns/kernel/plugin_manifest.h"
#include "fns/kernel/plugin_signature.h"
#include "fns/kernel/version.h"

namespace fns::kernel::host_detail {
namespace {

SemanticVersion host_semantic_version() {
    const auto parsed = parse_semantic_version(kVersionString);
    return parsed.value_or(
        SemanticVersion{kVersionMajor, kVersionMinor, kVersionPatch});
}

}  // namespace

bool prepare_plugin_slot(const PluginHostLoadRequest& request, LoadedPluginSlot& slot,
                         std::string& error) {
    PluginSignatureOptions signature;
    signature.policy = request.signature_policy;
    signature.public_key_hex = request.public_key;
    // 验签在 dlopen 之前完成：未通过策略时插件代码不会进入本进程。
    const auto check = verify_plugin_signature(request.plugin, signature);
    if (!check.ok()) {
        log_error("plugin signature rejected",
                  "{\"plugin\":\"" + json_escape(request.plugin.string()) + "\",\"reason\":\"" +
                      json_escape(check.message) + "\"}");
        error = "signature_failed: " + check.message;
        return false;
    }

    PluginHostLoadResult result;
    const auto manifest_file = plugin_manifest_path(request.plugin);
    std::error_code ec;
    if (std::filesystem::exists(manifest_file, ec)) {
        const auto manifest = load_plugin_manifest(manifest_file);
        if (!manifest) {
            error = "manifest_failed: " + manifest.error().to_string();
            log_error("plugin manifest rejected",
                      "{\"plugin\":\"" + json_escape(request.plugin.string()) +
                          "\",\"reason\":\"" + json_escape(error) + "\"}");
            return false;
        }
        const auto compat =
            check_plugin_compatibility(*manifest, kPluginAbiVersion, host_semantic_version());
        if (!compat.compatible) {
            error = "manifest_failed: " + compat.message;
            log_error("plugin manifest incompatible",
                      "{\"plugin\":\"" + json_escape(request.plugin.string()) +
                          "\",\"reason\":\"" + json_escape(compat.message) + "\"}");
            return false;
        }
        result.name = manifest->name;
        result.version = manifest->version.to_string();
        result.abi = manifest->abi;
    } else {
        // 无清单时保持旧行为：名称取文件名，版本留空，ABI 取宿主当前版本。
        result.name = request.plugin.stem().string();
        result.abi = kPluginAbiVersion;
    }

    std::string open_error;
    auto loaded = Plugin::open(request.plugin, open_error);
    if (!loaded) {
        log_error("plugin load failed",
                  "{\"plugin\":\"" + json_escape(request.plugin.string()) + "\",\"error\":\"" +
                      json_escape(open_error) + "\"}");
        error = "load_failed: " + open_error;
        return false;
    }
    auto registry = std::make_unique<CommandRegistry>();
    Plugin::AttachOptions attach;
    attach.command_timeout_ms = request.command_timeout_ms;
    attach.serial = request.serial;
    if (!loaded->attach(*registry, open_error, attach)) {
        error = "attach_failed: " + open_error;
        return false;
    }
    result.commands.reserve(loaded->registered_commands().size());
    for (const auto& command : loaded->registered_commands()) {
        result.commands.push_back({command.name, command.capability});
    }
    slot.plugin = std::move(loaded);
    slot.registry = std::move(registry);
    slot.result = std::move(result);
    return true;
}

}  // namespace fns::kernel::host_detail
