#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "fns/kernel/plugin_signature.h"

namespace fns::kernel {

enum class PluginInstallStatus : std::uint8_t {
    Installed,
    InvalidArgument,
    SignatureRejected,
    ManifestRejected,
    IoError,
};

// 磁盘级安装：把已下载的新插件验签后原子替换到稳定路径。
// 同步安装 `<source>.sig` 与 `<source>.manifest`；源侧缺失时移除目标对应文件。
struct PluginInstallOptions {
    std::filesystem::path source;
    std::filesystem::path target;
    // 验签策略与公钥；signature_file 为空时使用 `<source>.sig`。
    PluginSignatureOptions signature;
    bool install_manifest = true;
};

// 单个被替换/移除的文件及其备份；备份用于失败回滚。
struct PluginInstallEntry {
    std::filesystem::path path;
    bool had_previous = false;
    std::filesystem::path backup;
};

struct PluginInstallResult {
    PluginInstallStatus status = PluginInstallStatus::IoError;
    std::string message;
    std::vector<PluginInstallEntry> entries;

    bool ok() const noexcept { return status == PluginInstallStatus::Installed; }
};

// 验签 → 校验清单 → 同目录暂存 → 侧车文件优先、插件本体最后原子替换。
// 任一环节失败都会恢复已替换的文件并清理暂存，target 保持原样。
PluginInstallResult install_plugin(const PluginInstallOptions& options);

// 把 entries 中有备份的文件原子移回原位；无旧文件的条目直接删除。
void rollback_plugin_install(const PluginInstallResult& result);

// 安装被确认可用后删除备份文件。
void finalize_plugin_install(const PluginInstallResult& result);

}  // namespace fns::kernel
