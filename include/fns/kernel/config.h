#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "fns/kernel/window.h"

namespace fns::kernel {

enum class ConfigError {
    Syntax,        // 行语法不合法（缺少 '='、方括号未闭合等）
    InvalidValue,  // 值无法按字段类型解析
};

// Fenestra.toml 的应用配置视图；未出现的字段保留默认值。
struct AppConfig {
    std::string name = "Fenestra";
    std::string version = "0.1.0";
    std::string identifier;
    std::string frontend_dir = "frontend";
    std::string entry = "index.html";
    WindowOptions window;
    std::string content_security_policy;
    bool dev_reload = false;
};

// 解析 TOML 子集：支持 [section]、key = "string" | int | true/false 与 # 注释。
std::expected<AppConfig, ConfigError> parse_app_config(std::string_view text);

// 读取并解析配置文件；文件不可读时返回 Syntax。
std::expected<AppConfig, ConfigError> load_app_config(const std::filesystem::path& path);

}  // namespace fns::kernel
