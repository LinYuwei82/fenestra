#include "fns/kernel/config.h"

#include <cctype>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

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

}  // namespace

std::expected<AppConfig, ConfigError> parse_app_config(std::string_view text) {
    AppConfig config;
    std::string section;

    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::string_view raw =
            end == std::string_view::npos ? text.substr(start) : text.substr(start, end - start);
        start = end == std::string_view::npos ? text.size() + 1 : end + 1;

        const std::string_view line = trim(raw);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        if (line.front() == '[') {
            if (line.back() != ']') {
                return std::unexpected(ConfigError::Syntax);
            }
            section = std::string(trim(line.substr(1, line.size() - 2)));
            continue;
        }

        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            return std::unexpected(ConfigError::Syntax);
        }
        const std::string_view key = trim(line.substr(0, equals));
        const std::string_view value = strip_comment(trim(line.substr(equals + 1)));
        if (key.empty() || value.empty()) {
            return std::unexpected(ConfigError::Syntax);
        }

        if (section == "app") {
            if (key == "name") {
                config.name = unquote(value);
            } else if (key == "version") {
                config.version = unquote(value);
            } else if (key == "identifier") {
                config.identifier = unquote(value);
            }
        } else if (section == "window") {
            if (key == "title") {
                config.window.title = unquote(value);
            } else if (key == "width") {
                if (!parse_int(value, config.window.width)) {
                    return std::unexpected(ConfigError::InvalidValue);
                }
            } else if (key == "height") {
                if (!parse_int(value, config.window.height)) {
                    return std::unexpected(ConfigError::InvalidValue);
                }
            } else if (key == "resizable") {
                if (!parse_bool(value, config.window.resizable)) {
                    return std::unexpected(ConfigError::InvalidValue);
                }
            }
        } else if (section == "build") {
            if (key == "frontend_dir" || key == "frontend") {
                config.frontend_dir = unquote(value);
            } else if (key == "entry") {
                config.entry = unquote(value);
            } else if (key == "dev_reload") {
                if (!parse_bool(value, config.dev_reload)) {
                    return std::unexpected(ConfigError::InvalidValue);
                }
            }
        } else if (section == "security") {
            if (key == "csp" || key == "content_security_policy") {
                config.content_security_policy = unquote(value);
            }
        }
    }
    return config;
}

std::expected<AppConfig, ConfigError> load_app_config(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::unexpected(ConfigError::Syntax);
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parse_app_config(text);
}

}  // namespace fns::kernel
