#include "config_lexical.h"

#include <cctype>
#include <utility>

#include "fns/kernel/url_policy.h"

namespace fns::kernel::detail {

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
           section == "shell" || section == "http" || section == "plugins" || section == "host" ||
           section == "instance" || section == "crash" || section == "webview" ||
           section == "runtime";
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

std::expected<void, ConfigError> parse_http_section(std::string_view key, std::string_view value,
                                                    std::size_t line_number, AppConfig& config) {
    auto invalid = [&](ConfigErrorKind kind, std::string_view why) {
        return std::unexpected(
            make_error(kind, line_number, std::string(key) + ": " + std::string(why)));
    };
    if (key == "allowed_hosts") {
        std::string_view inner = value;
        if (!inner.empty() && inner.front() == '[') {
            if (inner.size() < 2 || inner.back() != ']') {
                return invalid(ConfigErrorKind::InvalidValue, "allowed_hosts 数组未闭合");
            }
            inner = trim(inner.substr(1, inner.size() - 2));
        } else {
            // 字符串形整体去引号后逐项拆分（parse_list 的整体去引号对
            // 「每项各自带引号」的列表会截错，这里逐 token unquote）。
            inner = trim(inner);
            if (inner.size() >= 2 && inner.front() == '"' && inner.back() == '"') {
                inner = trim(inner.substr(1, inner.size() - 2));
            }
        }
        std::vector<std::string> hosts;
        std::size_t start = 0;
        while (!inner.empty() && start <= inner.size()) {
            const std::size_t comma = inner.find(',', start);
            const std::string_view item = trim(inner.substr(
                start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
            if (!item.empty()) {
                const auto origin = normalize_connect_origin(unquote(item));
                if (!origin) {
                    return invalid(ConfigErrorKind::InvalidValue,
                                   "'" + std::string(unquote(item)) +
                                       "' 需为 scheme://host[:port] 精确 origin（http/https，"
                                       "不含路径/查询/凭据）");
                }
                hosts.push_back(*origin);
            }
            if (comma == std::string_view::npos) {
                break;
            }
            start = comma + 1;
        }
        config.http.allowed_hosts = std::move(hosts);
        return {};
    }
    if (key == "max_response_bytes") {
        if (!parse_int(value, config.http.max_response_bytes) ||
            config.http.max_response_bytes <= 0) {
            return invalid(ConfigErrorKind::InvalidValue, "需要正整数");
        }
        return {};
    }
    return std::unexpected(
        make_error(ConfigErrorKind::UnknownKey, line_number, "http 未知键 " + std::string(key)));
}

namespace {

// [package] resources 路径形态：项目/产物内相对路径——禁绝对路径、盘符、UNC
// 与 `..` 段（src 越出项目根或 dest 越出应用目录都是注入面）。
bool is_inside_relative_path(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.front() == '\\') {
        return false;
    }
    if (path.size() >= 2 && path[1] == ':') {
        return false;
    }
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t sep = path.find_first_of("/\\", start);
        const std::string_view segment = path.substr(
            start, sep == std::string_view::npos ? std::string_view::npos : sep - start);
        if (segment == "..") {
            return false;
        }
        if (sep == std::string_view::npos) {
            break;
        }
        start = sep + 1;
    }
    return true;
}

}  // namespace

std::expected<void, ConfigError> parse_package_resource_entry(std::string_view key,
                                                              std::string_view value,
                                                              std::size_t line_number,
                                                              PackageResourceConfig& entry) {
    if (key != "src" && key != "dest") {
        return std::unexpected(make_error(ConfigErrorKind::UnknownKey, line_number,
                                          "package.resources 未知键 " + std::string(key)));
    }
    std::string path = unquote(value);
    if (!is_inside_relative_path(path)) {
        return std::unexpected(make_error(
            ConfigErrorKind::InvalidValue, line_number,
            std::string(key) + " '" + path + "' 需为相对路径（禁绝对路径/盘符/`..` 段）"));
    }
    (key == "src" ? entry.src : entry.dest) = std::move(path);
    return {};
}

std::expected<void, ConfigError> validate_shell_entries(
    const ShellConfig& shell, const std::vector<std::size_t>& entry_lines) {
    for (std::size_t i = 0; i < shell.allowed.size(); ++i) {
        const ShellProgramConfig& entry = shell.allowed[i];
        const std::size_t entry_line = i < entry_lines.size() ? entry_lines[i] : 0;
        if (entry.name.empty()) {
            return std::unexpected(make_error(ConfigErrorKind::MissingRequired, entry_line,
                                              "[[shell.allowed]] 条目缺 name"));
        }
        if (entry.path.empty()) {
            return std::unexpected(make_error(ConfigErrorKind::MissingRequired, entry_line,
                                              "shell.allowed name='" + entry.name + "' 缺 path"));
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (shell.allowed[j].name == entry.name) {
                return std::unexpected(make_error(ConfigErrorKind::InvalidValue, entry_line,
                                                  "shell.allowed name 重复 '" + entry.name + "'"));
            }
        }
    }
    return {};
}

std::expected<void, ConfigError> validate_package_resources(
    const std::vector<PackageResourceConfig>& resources,
    const std::vector<std::size_t>& entry_lines) {
    for (std::size_t i = 0; i < resources.size(); ++i) {
        const PackageResourceConfig& entry = resources[i];
        const std::size_t entry_line = i < entry_lines.size() ? entry_lines[i] : 0;
        if (entry.src.empty()) {
            return std::unexpected(make_error(ConfigErrorKind::MissingRequired, entry_line,
                                              "[[package.resources]] 条目缺 src"));
        }
        if (entry.dest.empty()) {
            return std::unexpected(make_error(ConfigErrorKind::MissingRequired, entry_line,
                                              "package.resources src='" + entry.src + "' 缺 dest"));
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (resources[j].dest == entry.dest) {
                return std::unexpected(
                    make_error(ConfigErrorKind::InvalidValue, entry_line,
                               "package.resources dest 重复 '" + entry.dest + "'"));
            }
        }
    }
    return {};
}

}  // namespace fns::kernel::detail
