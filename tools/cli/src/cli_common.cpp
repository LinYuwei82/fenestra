#include "cli_common.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string_view>
#include <system_error>

namespace fns::cli {
namespace fs = std::filesystem;

// 从目标目录推导合法项目名：`fns init .` 等相对路径不能退化成 "."。
// 非法字符统一替换为下划线，保证 CMake 工程/目标名与可执行文件名可用。
std::string project_name_from_dir(const fs::path& dir) {
    std::error_code ec;
    // weakly_canonical 把 "." / ".." 解析成真实目录，避免 filename() 退化成 "."。
    fs::path resolved = fs::weakly_canonical(dir, ec);
    if (ec) {
        resolved = fs::absolute(dir, ec);
    }
    std::string raw = (ec ? dir : resolved).filename().string();
    if (raw.empty() || raw == "." || raw == "..") {
        raw = "my_fenestra";
    }
    std::string name;
    name.reserve(raw.size());
    for (const char c : raw) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) != 0 || c == '_' || c == '-') {
            name.push_back(c);
        } else {
            name.push_back('_');
        }
    }
    if (name.empty()) {
        name = "my_fenestra";
    }
    if (std::isdigit(static_cast<unsigned char>(name.front())) != 0) {
        name.insert(0, "app_");
    }
    return name;
}

bool target_supported_here(const std::string& target) {
#if defined(_WIN32)
    return target == "zip" || target == "nsis" || target == "msi";
#elif defined(__APPLE__)
    return target == "zip" || target == "dmg";
#else
    return target == "zip" || target == "deb" || target == "appimage";
#endif
}

std::string platform_token() {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

std::string get_env(const char* name) {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return {};
    }
    std::string text(value);
    std::free(value);
    return text;
#else
    const char* raw = std::getenv(name);
    return raw == nullptr ? std::string() : std::string(raw);
#endif
}

bool windows_sign_credential_present() {
    const bool ats_ready = !get_env("FNS_ATS_ENDPOINT").empty() &&
                           !get_env("FNS_ATS_ACCOUNT").empty() &&
                           !get_env("FNS_ATS_PROFILE").empty();
    return ats_ready || !get_env("FNS_SIGN_PFX_BASE64").empty();
}

std::string macos_notary_missing_env() {
    std::string missing;
    for (const char* name : {"FNS_NOTARY_APPLE_ID", "FNS_NOTARY_PASSWORD", "FNS_NOTARY_TEAM_ID"}) {
        if (!get_env(name).empty()) {
            continue;
        }
        if (!missing.empty()) {
            missing += "/";
        }
        missing += name;
    }
    return missing;
}

namespace {

std::string strip_ws(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

}  // namespace

std::string json_string_field(const std::string& text, const std::string& key) {
    const std::string pattern = "\"" + key + "\"";
    const std::size_t key_at = text.find(pattern);
    if (key_at == std::string::npos) {
        return {};
    }
    const std::size_t colon = text.find(':', key_at + pattern.size());
    if (colon == std::string::npos) {
        return {};
    }
    const std::size_t open = text.find('"', colon + 1);
    if (open == std::string::npos) {
        return {};
    }
    const std::size_t close = text.find('"', open + 1);
    if (close == std::string::npos) {
        return {};
    }
    return text.substr(open + 1, close - open - 1);
}

std::vector<std::string> json_array_strings(const std::string& text, const std::string& key) {
    std::vector<std::string> items;
    const std::string pattern = "\"" + key + "\"";
    const std::size_t key_at = text.find(pattern);
    if (key_at == std::string::npos) {
        return items;
    }
    const std::size_t open = text.find('[', key_at + pattern.size());
    const std::size_t close = text.find(']', open == std::string::npos ? 0 : open);
    if (open == std::string::npos || close == std::string::npos) {
        return items;
    }
    const std::string body = text.substr(open + 1, close - open - 1);
    std::size_t at = 0;
    while ((at = body.find('"', at)) != std::string::npos) {
        const std::size_t end = body.find('"', at + 1);
        if (end == std::string::npos) {
            break;
        }
        items.push_back(body.substr(at + 1, end - at - 1));
        at = end + 1;
    }
    return items;
}

std::string jq_arg(const std::string& expr) {
#if defined(_WIN32)
    return "\"" + expr + "\"";
#else
    return "'" + expr + "'";
#endif
}

std::string git_no_prompt_prefix() {
#if defined(_WIN32)
    return "set GIT_TERMINAL_PROMPT=0&& ";
#else
    return "GIT_TERMINAL_PROMPT=0 ";
#endif
}

std::string read_file_text(const fs::path& path) {
    std::ifstream file(path);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

std::vector<std::string> split_nonempty_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        const std::string cut = strip_ws(line);
        if (!cut.empty()) {
            lines.push_back(cut);
        }
    }
    return lines;
}

namespace {

// 粗粒度通配（只认 '*'，可跨 '/'）＝§5.2 兜底子集，非完整 gitignore 引擎。
bool ignore_glob(std::string_view text, std::string_view pattern) {
    std::size_t ti = 0;
    std::size_t pi = 0;
    std::size_t star = std::string_view::npos;
    std::size_t mark = 0;
    while (ti < text.size()) {
        if (pi < pattern.size() && pattern[pi] == text[ti]) {
            ++ti;
            ++pi;
            continue;
        }
        if (pi < pattern.size() && pattern[pi] == '*') {
            star = pi;
            mark = ti;
            ++pi;
            continue;
        }
        if (star != std::string_view::npos) {
            pi = star + 1;
            ti = ++mark;
            continue;
        }
        return false;
    }
    while (pi < pattern.size() && pattern[pi] == '*') {
        ++pi;
    }
    return pi == pattern.size();
}

}  // namespace

bool path_covered_by_ignore_file(const fs::path& project, const fs::path& file, std::string& rule) {
    const std::string body = read_file_text(project / ".gitignore");
    if (body.empty()) {
        return false;
    }
    std::error_code ec;
    const fs::path rel = fs::relative(fs::weakly_canonical(file, ec),
                                      fs::weakly_canonical(project, ec), ec);
    if (ec) {
        return false;
    }
    std::string path = rel.generic_string();
    while (path.starts_with("./")) {
        path.erase(0, 2);
    }
    if (path.empty() || path.starts_with("..")) {
        return false;  // 不在项目树内＝本文件不参与判定（调用方另有硬编码路径门禁）
    }
    const std::size_t last_slash = path.rfind('/');
    const std::string base = last_slash == std::string::npos ? path : path.substr(last_slash + 1);
    bool ignored = false;
    for (const std::string& raw : split_nonempty_lines(body)) {
        std::string pattern = raw;
        if (pattern.front() == '#') {
            continue;
        }
        const bool negate = pattern.front() == '!';
        if (negate) {
            pattern.erase(0, 1);
        }
        bool dir_only = false;
        if (!pattern.empty() && pattern.back() == '/') {
            pattern.pop_back();
            dir_only = true;
        }
        if (pattern.empty() || pattern == "**") {
            continue;
        }
        bool hit = false;
        if (pattern.front() == '/') {
            pattern.erase(0, 1);
            hit = ignore_glob(path, pattern);
        } else if (pattern.find('/') == std::string::npos) {
            hit = ignore_glob(base, pattern);  // 无斜杠＝任意层级按名匹配
        } else {
            hit = ignore_glob(path, pattern);
            if (dir_only && !hit && path.size() > pattern.size() + 1) {
                hit = path.compare(0, pattern.size() + 1, pattern + "/") == 0;
            }
        }
        if (hit) {
            ignored = !negate;  // 最后命中的规则胜出（与 git 一致）
            rule = raw;
        }
    }
    return ignored;
}

}  // namespace fns::cli
