#pragma once

#include <expected>
#include <filesystem>

#include "fns/kernel/config.h"
#include "fns/kernel/runtime.h"

namespace fns::kernel {

// 读取并解析配置文件；文件不可读时返回行号 0 的 Syntax 错误。
std::expected<AppConfig, ConfigError> load_app_config(const std::filesystem::path& path);

// 把 Fenestra.toml 声明的运行时字段（window/security/instance/crash/runtime 等）
// 应用到 RuntimeConfig：非空字符串覆盖默认值，其余直接赋值。
// permissions/package/update/plugins 属于安全与打包域，由应用代码另行接线。
void apply_runtime_options(const AppConfig& config, RuntimeConfig& runtime);

}  // namespace fns::kernel
