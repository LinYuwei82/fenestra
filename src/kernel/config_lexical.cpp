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
    // 9 位封顶＝999999999，int 不溢出；6 位旧上限把 max_response_bytes=2097152
    // （默认 2 MiB 文档口径）这类合法值误判为「需要正整数」（#9 WP4 模板判据）。
    if (value.empty() || value.size() > 9) {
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

// 去掉行内注释：未加引号的值把首个 # 视作注释起点；加引号的值先定位闭引号，
// 其后仅剩空白或 # 注释才剥掉（api.md §8 既有样例 `host = "bin/x"  # …` 形态）。
// 闭引号后仍有杂项＝原样交下游报错；引号未闭合＝原样（既有校验路径）。
std::string_view strip_comment(std::string_view value) {
    if (!value.empty() && value.front() == '"') {
        const std::size_t close = value.find('"', 1);
        if (close == std::string_view::npos) {
            return value;
        }
        const std::string_view tail = trim(value.substr(close + 1));
        if (tail.empty() || tail.front() == '#') {
            return value.substr(0, close + 1);
        }
        return value;
    }
    const std::size_t hash = value.find('#');
    return hash == std::string_view::npos ? value : trim(value.substr(0, hash));
}

// 逗号分隔列表，兼容三形态：裸 `a, b`／整体字符串 `"a, b"`／TOML 数组 `["a", "b"]`。
// 拆逗点只认引号外（引号内逗号归条目自身，如 `["a,b", "c"]`）；整体字符串形沿用
// 旧语义＝先剥外层引号再逐逗点拆。旧实现的「整体剥引号」会把每项各自带引号的
// 列表截坏（parse_http_section 判例的同坑根修，全列表键统一走这里）。
std::vector<std::string> parse_list(std::string_view value) {
    std::string_view body = trim(value);
    if (body.size() >= 2 && body.front() == '[' && body.back() == ']') {
        body = trim(body.substr(1, body.size() - 2));
    } else if (body.size() >= 2 && body.front() == '"' && body.back() == '"') {
        body = body.substr(1, body.size() - 2);
    }
    std::vector<std::string> items;
    std::size_t start = 0;
    bool in_quotes = false;
    for (std::size_t pos = 0; pos <= body.size(); ++pos) {
        if (pos < body.size() && body[pos] == '"') {
            in_quotes = !in_quotes;
        }
        const bool boundary = pos == body.size() || (!in_quotes && body[pos] == ',');
        if (!boundary) {
            continue;
        }
        const std::string_view item = trim(body.substr(start, pos - start));
        if (!item.empty()) {
            items.push_back(unquote(item));
        }
        start = pos + 1;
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
        const std::string_view list = trim(value);
        if (!list.empty() && list.front() == '[' && list.back() != ']') {
            return invalid(ConfigErrorKind::InvalidValue, "allowed_hosts 数组未闭合");
        }
        std::vector<std::string> hosts;
        for (const std::string& host : parse_list(list)) {
            const auto origin = normalize_connect_origin(host);
            if (!origin) {
                return invalid(ConfigErrorKind::InvalidValue,
                               "'" + host +
                                   "' 需为 scheme://host[:port] 精确 origin（http/https，"
                                   "不含路径/查询/凭据）");
            }
            hosts.push_back(*origin);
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
