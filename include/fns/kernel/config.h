#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/window.h"

namespace fns::kernel {

enum class ConfigErrorKind {
    Syntax,          // 行语法不合法（缺少 '='、方括号未闭合等）
    InvalidValue,    // 值无法按字段类型解析或超出允许范围
    UnknownSection,  // 未知的 [section]
    UnknownKey,      // 已知 section 中的未知键
    MissingRequired  // 必填字段缺失或组合不合法
};

// 带行号（1 起）的配置错误；to_string 返回 "line N: message"。
struct ConfigError {
    ConfigErrorKind kind = ConfigErrorKind::Syntax;
    std::size_t line = 0;
    std::string message;

    std::string to_string() const;
};

// 权限声明：默认拒绝；allow/deny 为能力名列表。
struct PermissionConfig {
    bool default_allow = false;
    std::vector<std::string> allow;
    std::vector<std::string> deny;
};

// 打包声明：产物名、厂商、图标源图与目标格式。
struct PackageConfig {
    std::string name;
    std::string vendor;
    std::string icon;
    std::string formats;  // 逗号分隔：zip, tgz, deb, dmg, msi, appimage
    bool appimage = false;
};

// 更新声明：清单地址、发布渠道与签名公钥。
struct UpdateConfig {
    bool enabled = false;
    std::string endpoint;
    std::string channel = "stable";
    std::string public_key;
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
    std::vector<std::string> allowed_connect_origins;
    bool dev_reload = false;
    PermissionConfig permissions;
    PackageConfig package;
    UpdateConfig update;
};

// 解析 TOML 子集：支持 [section]、key = "string" | int | true/false、逗号分隔列表与 # 注释。
// 未知 section/键、取值非法与必填缺失都会返回带行号的 ConfigError。
std::expected<AppConfig, ConfigError> parse_app_config(std::string_view text);

// 读取并解析配置文件；文件不可读时返回行号 0 的 Syntax 错误。
std::expected<AppConfig, ConfigError> load_app_config(const std::filesystem::path& path);

}  // namespace fns::kernel
