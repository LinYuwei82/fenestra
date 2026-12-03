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
// package/update/plugins 属于打包与插件域，由应用代码另行接线；
// permissions 见 apply_permission_options。
void apply_runtime_options(const AppConfig& config, RuntimeConfig& runtime);

// 把 [permissions] 声明应用到能力白名单：default_allow → set_default，
// allow/deny 逐条授予/收回。能力名语法已在 parse_app_config 期校验（带行号）。
// 注意顺序语义：应用代码后续的 security().allow()/deny() 调用仍可覆盖。
void apply_permission_options(const AppConfig& config, CapabilityPolicy& security);

}  // namespace fns::kernel
