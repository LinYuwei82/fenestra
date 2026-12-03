#include "fns/kernel/config.h"

#include <cctype>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/url_policy.h"

namespace fns::kernel {
namespace {

std::string_view trim(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::string unquote(std::string_view value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        return std::string(value.substr(1, value.size() - 2));
    }
    return std::string(value);
}

bool parse_bool(std::string_view value, bool& out) {
    if (value == "true" || value == "on" || value == "1") {
        out = true;
        return true;
    }
    if (value == "false" || value == "off" || value == "0") {
        out = false;
        return true;
    }
    return false;
}

bool parse_int(std::string_view value, int& out) {
    if (value.empty() || value.size() > 6) {
        return false;
    }
    int result = 0;
    for (const char c : value) {
        if (c < '0' || c > '9') {
            return false;
        }
        result = result * 10 + (c - '0');
    }
    out = result;
    return true;
}

// 去掉未加引号值的行内注释：只有值不以引号开头时才把 # 视作注释起点。
std::string_view strip_comment(std::string_view value) {
    if (!value.empty() && value.front() == '"') {
        return value;
    }
    const std::size_t hash = value.find('#');
    return hash == std::string_view::npos ? value : trim(value.substr(0, hash));
}

// 逗号分隔列表：先去掉整体引号，再逐项去空白与可选引号，忽略空项。
std::vector<std::string> parse_list(std::string_view value) {
    std::vector<std::string> items;
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
    }
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t comma = value.find(',', start);
        const std::string_view item =
            trim(comma == std::string_view::npos ? value.substr(start)
                                                 : value.substr(start, comma - start));
        if (!item.empty()) {
            items.push_back(unquote(item));
        }
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return items;
}

ConfigError make_error(ConfigErrorKind kind, std::size_t line, std::string message) {
    return ConfigError{kind, line, std::move(message)};
}

bool is_known_section(std::string_view section) {
    return section == "app" || section == "window" || section == "build" || section == "security" ||
           section == "permissions" || section == "package" || section == "update" ||
           section == "plugins" || section == "host" || section == "instance" ||
           section == "crash" || section == "webview" || section == "runtime";
}

// 公钥为 32 字节 Ed25519 公钥的十六进制表示（64 个十六进制字符）。
bool is_public_key_valid(std::string_view key) {
    if (key.size() != 64) {
        return false;
    }
    for (const char c : key) {
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex) {
            return false;
        }
    }
    return true;
}

std::string strip_ed25519_prefix(std::string key) {
    constexpr std::string_view prefix = "ed25519:";
    if (key.starts_with(prefix)) {
        key.erase(0, prefix.size());
    }
    return key;
}

bool is_identifier_valid(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    for (const char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool is_format_valid(std::string_view format) {
    return format == "zip" || format == "tgz" || format == "deb" || format == "dmg" ||
           format == "msi" || format == "appimage";
}

}  // namespace

std::string ConfigError::to_string() const {
    if (line == 0) {
        return message;
    }
    return "line " + std::to_string(line) + ": " + message;
}

std::expected<AppConfig, ConfigError> parse_app_config(std::string_view text) {
    AppConfig config;
    std::string section;
    std::size_t line_number = 0;

    // 跨字段校验需要的行号。
    std::size_t update_enabled_line = 0;
    std::size_t update_endpoint_line = 0;
    std::size_t update_channel_line = 0;
    std::size_t plugins_enabled_line = 0;
    std::size_t plugins_policy_line = 0;
    std::size_t plugins_section_line = 0;
    bool plugins_declared = false;

    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::string_view raw =
            end == std::string_view::npos ? text.substr(start) : text.substr(start, end - start);
        start = end == std::string_view::npos ? text.size() + 1 : end + 1;
        ++line_number;

        const std::string_view line = trim(raw);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        if (line.front() == '[') {
            if (line.back() != ']') {
                return std::unexpected(
                    make_error(ConfigErrorKind::Syntax, line_number, "section 未闭合"));
            }
            section = std::string(trim(line.substr(1, line.size() - 2)));
            if (!is_known_section(section)) {
                return std::unexpected(make_error(ConfigErrorKind::UnknownSection, line_number,
                                                  "未知 section [" + section + "]"));
            }
            if (section == "plugins") {
                plugins_declared = true;
                plugins_section_line = line_number;
            }
            continue;
        }

        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            return std::unexpected(make_error(ConfigErrorKind::Syntax, line_number, "缺少 '='"));
        }
        const std::string_view key = trim(line.substr(0, equals));
        const std::string_view value = strip_comment(trim(line.substr(equals + 1)));
        if (key.empty() || value.empty()) {
            return std::unexpected(make_error(ConfigErrorKind::Syntax, line_number, "键或值为空"));
        }
        const std::string key_name(key);

        auto invalid = [&](std::string_view why) {
            return std::unexpected(make_error(ConfigErrorKind::InvalidValue, line_number,
                                              std::string(key_name) + ": " + std::string(why)));
        };

        if (section.empty()) {
            return std::unexpected(
                make_error(ConfigErrorKind::Syntax, line_number, "键值必须位于某个 [section] 内"));
        }

        if (section == "app") {
            if (key == "name") {
                config.name = unquote(value);
                if (config.name.empty()) {
                    return std::unexpected(make_error(ConfigErrorKind::MissingRequired, line_number,
                                                      "app.name 不能为空"));
                }
            } else if (key == "version") {
                config.version = unquote(value);
            } else if (key == "identifier") {
                config.identifier = unquote(value);
                if (!is_identifier_valid(config.identifier)) {
                    return invalid("identifier 只允许字母、数字、'.'、'_'、'-'");
                }
            } else {
                return std::unexpected(
                    make_error(ConfigErrorKind::UnknownKey, line_number, "app 未知键 " + key_name));
            }
        } else if (section == "window") {
            if (key == "title") {
                config.window.title = unquote(value);
            } else if (key == "width" || key == "height") {
                int parsed = 0;
                if (!parse_int(value, parsed) || parsed <= 0) {
                    return invalid("需要正整数");
                }
                (key == "width" ? config.window.width : config.window.height) = parsed;
            } else if (key == "resizable") {
                if (!parse_bool(value, config.window.resizable)) {
                    return invalid("需要 true/false");
                }
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "window 未知键 " + key_name));
            }
        } else if (section == "build") {
            if (key == "frontend_dir" || key == "frontend") {
                config.frontend_dir = unquote(value);
            } else if (key == "entry") {
                config.entry = unquote(value);
            } else if (key == "dev_reload") {
                if (!parse_bool(value, config.dev_reload)) {
                    return invalid("需要 true/false");
                }
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "build 未知键 " + key_name));
            }
        } else if (section == "security") {
            if (key == "csp" || key == "content_security_policy") {
                config.content_security_policy = unquote(value);
            } else if (key == "allowed_connect_origins") {
                for (const std::string& origin : parse_list(value)) {
                    if (!normalize_connect_origin(origin)) {
                        return invalid("非法外部源 " + origin);
                    }
                    config.allowed_connect_origins.push_back(origin);
                }
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "security 未知键 " + key_name));
            }
        } else if (section == "permissions") {
            if (key == "default_allow") {
                if (!parse_bool(value, config.permissions.default_allow)) {
                    return invalid("需要 true/false");
                }
            } else if (key == "allow" || key == "deny") {
                std::vector<std::string> capabilities = parse_list(value);
                // 能力名与命令同名（字母/数字/._-）；拼错的条目会静默失去
                // 授权效果，解析期即报错并给行号。
                for (const std::string& capability : capabilities) {
                    if (!is_identifier_valid(capability)) {
                        return invalid("能力名 '" + capability +
                                       "' 只允许字母、数字、'.'、'_'、'-'");
                    }
                }
                (key == "allow" ? config.permissions.allow : config.permissions.deny) =
                    std::move(capabilities);
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "permissions 未知键 " + key_name));
            }
        } else if (section == "package") {
            if (key == "name") {
                config.package.name = unquote(value);
            } else if (key == "vendor") {
                config.package.vendor = unquote(value);
            } else if (key == "icon") {
                config.package.icon = unquote(value);
            } else if (key == "formats") {
                for (const std::string& format : parse_list(value)) {
                    if (!is_format_valid(format)) {
                        return invalid("未知格式 " + format);
                    }
                }
                config.package.formats = unquote(value);
            } else if (key == "appimage") {
                if (!parse_bool(value, config.package.appimage)) {
                    return invalid("需要 true/false");
                }
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "package 未知键 " + key_name));
            }
        } else if (section == "update") {
            if (key == "enabled") {
                if (!parse_bool(value, config.update.enabled)) {
                    return invalid("需要 true/false");
                }
                update_enabled_line = line_number;
            } else if (key == "endpoint") {
                config.update.endpoint = unquote(value);
                update_endpoint_line = line_number;
            } else if (key == "channel") {
                config.update.channel = unquote(value);
                update_channel_line = line_number;
            } else if (key == "public_key") {
                config.update.public_key = unquote(value);
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "update 未知键 " + key_name));
            }
        } else if (section == "plugins") {
            if (key == "enabled") {
                if (!parse_bool(value, config.plugins.enabled)) {
                    return invalid("需要 true/false");
                }
                plugins_enabled_line = line_number;
            } else if (key == "host") {
                config.plugins.host = unquote(value);
            } else if (key == "max_restarts") {
                if (!parse_int(value, config.plugins.max_restarts)) {
                    return invalid("需要非负整数");
                }
            } else if (key == "startup_timeout_ms") {
                if (!parse_int(value, config.plugins.startup_timeout_ms) ||
                    config.plugins.startup_timeout_ms <= 0) {
                    return invalid("需要正整数");
                }
            } else if (key == "command_timeout_ms") {
                if (!parse_int(value, config.plugins.command_timeout_ms) ||
                    config.plugins.command_timeout_ms <= 0) {
                    return invalid("需要正整数");
                }
            } else if (key == "serial") {
                if (!parse_bool(value, config.plugins.serial)) {
                    return invalid("需要 true/false");
                }
            } else if (key == "signature_policy") {
                config.plugins.signature_policy = unquote(value);
                if (config.plugins.signature_policy != "require" &&
                    config.plugins.signature_policy != "allow-unsigned") {
                    return invalid("只允许 require 或 allow-unsigned");
                }
                plugins_policy_line = line_number;
            } else if (key == "public_key") {
                config.plugins.public_key = strip_ed25519_prefix(unquote(value));
                if (!is_public_key_valid(config.plugins.public_key)) {
                    return invalid("需要 64 位十六进制 Ed25519 公钥");
                }
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "plugins 未知键 " + key_name));
            }
        } else if (section == "host") {
            if (key == "log_path") {
                config.host.log_path = unquote(value);
            } else if (key == "max_memory_mb") {
                if (!parse_int(value, config.host.max_memory_mb)) {
                    return invalid("需要非负整数");
                }
            } else if (key == "max_cpu_seconds") {
                if (!parse_int(value, config.host.max_cpu_seconds)) {
                    return invalid("需要非负整数");
                }
            } else if (key == "heartbeat_ms") {
                if (!parse_int(value, config.host.heartbeat_ms)) {
                    return invalid("需要非负整数");
                }
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "host 未知键 " + key_name));
            }
        } else if (section == "instance") {
            if (key == "single_instance_id") {
                config.instance.single_instance_id = unquote(value);
            } else if (key == "deep_link_scheme") {
                config.instance.deep_link_scheme = unquote(value);
            } else if (key == "activate_on_forward") {
                if (!parse_bool(value, config.instance.activate_on_forward)) {
                    return invalid("需要 true/false");
                }
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "instance 未知键 " + key_name));
            }
        } else if (section == "crash") {
            if (key == "enabled") {
                if (!parse_bool(value, config.crash.enabled)) {
                    return invalid("需要 true/false");
                }
            } else if (key == "dump_dir") {
                config.crash.dump_dir = unquote(value);
            } else if (key == "app_id") {
                config.crash.app_id = unquote(value);
            } else if (key == "app_version") {
                config.crash.app_version = unquote(value);
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "crash 未知键 " + key_name));
            }
        } else if (section == "webview") {
            if (key == "user_data_dir") {
                config.webview.user_data_dir = unquote(value);
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "webview 未知键 " + key_name));
            }
        } else if (section == "runtime") {
            if (key == "strict_csp") {
                if (!parse_bool(value, config.runtime.strict_csp)) {
                    return invalid("需要 true/false");
                }
            } else if (key == "dev_metrics_panel") {
                if (!parse_bool(value, config.runtime.dev_metrics_panel)) {
                    return invalid("需要 true/false");
                }
            } else if (key == "webview_auto_restart") {
                if (!parse_bool(value, config.runtime.webview_auto_restart)) {
                    return invalid("需要 true/false");
                }
            } else if (key == "webview_max_restarts") {
                if (!parse_int(value, config.runtime.webview_max_restarts) ||
                    config.runtime.webview_max_restarts < 0) {
                    return invalid("需要非负整数");
                }
            } else if (key == "ipc_workers") {
                if (!parse_int(value, config.runtime.ipc_workers) ||
                    config.runtime.ipc_workers < 0) {
                    return invalid("需要非负整数");
                }
            } else if (key == "forward_accessibility_preferences") {
                if (!parse_bool(value, config.runtime.forward_accessibility_preferences)) {
                    return invalid("需要 true/false");
                }
            } else {
                return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                                  "runtime 未知键 " + key_name));
            }
        }
    }

    // 跨字段校验：更新开启时必须有合法清单地址与渠道。
    if (config.update.enabled) {
        if (config.update.endpoint.empty()) {
            return std::unexpected(make_error(ConfigErrorKind::MissingRequired, update_enabled_line,
                                              "update.enabled 需要同时配置 endpoint"));
        }
        if (!config.update.endpoint.starts_with("http://") &&
            !config.update.endpoint.starts_with("https://")) {
            return std::unexpected(make_error(ConfigErrorKind::InvalidValue, update_endpoint_line,
                                              "update.endpoint 必须是 http(s) 地址"));
        }
        if (config.update.channel != "stable" && config.update.channel != "beta") {
            return std::unexpected(make_error(ConfigErrorKind::InvalidValue, update_channel_line,
                                              "update.channel 只允许 stable/beta"));
        }
    }

    // 跨字段校验：显式声明 [plugins] 且要求验签时，必须给出公钥。
    if (plugins_declared && config.plugins.enabled &&
        config.plugins.signature_policy == "require" && config.plugins.public_key.empty()) {
        std::size_t line = plugins_policy_line;
        if (line == 0) {
            line = plugins_enabled_line;
        }
        if (line == 0) {
            line = plugins_section_line;
        }
        return std::unexpected(
            make_error(ConfigErrorKind::MissingRequired, line,
                       "plugins.signature_policy = \"require\" 需要同时配置 public_key"));
    }
    return config;
}

}  // namespace fns::kernel
