// [package] resources 构建期侧实现（口径与 kernel config_lexical 的
// [[package.resources]] 校验一致；两侧词法改动须同步——CLI 不链 fns_kernel）。
#include "package_resources.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

std::string trim(std::string_view text) {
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

std::string unquote(std::string_view value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        return std::string(value.substr(1, value.size() - 2));
    }
    return std::string(value);
}

// 引号值按闭引号剥行尾注释（kernel e065073 同口径同步）：旧「引号开头＝原样返回」
// 会把 `dest = "bin/x"  # 注` 的尾注释连引号一起当路径落盘。闭引号后仍有杂项＝
// 原样交下游报错；引号未闭合＝原样。调用方须先 trim 再传入（kernel config.cpp 同形，
// 否则前导空白令引号分支永不命中）——变异判例：不 trim 时新旧实现行为全同＝假绿。
std::string_view strip_comment(std::string_view value) {
    if (!value.empty() && value.front() == '"') {
        const std::size_t close = value.find('"', 1);
        if (close == std::string_view::npos) {
            return value;
        }
        const std::string tail = trim(value.substr(close + 1));
        if (tail.empty() || tail.front() == '#') {
            return value.substr(0, close + 1);
        }
        return value;
    }
    const std::size_t hash = value.find('#');
    return hash == std::string_view::npos ? value : value.substr(0, hash);
}

// UTF-8 字节串→路径：Win 下 narrow 串隐式构造 fs::path 走 ANSI 代码页，
// TOML（UTF-8）里的非 ASCII 段会被双重编码落盘（中文→涓枃，Win200 真机判例）；
// 须先转宽字符再进 path。POSIX 下字节串即原生路径，原样透传。
fs::path utf8_path(std::string_view text) {
#if defined(_WIN32)
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return fs::path(wide);
#else
    return fs::path(std::string(text));
#endif
}

std::string utf8_display(const fs::path& path) {
#if defined(_WIN32)
    const std::wstring wide = path.wstring();
    const int size =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                            nullptr, nullptr);
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), size,
                        nullptr, nullptr);
    return out;
#else
    return path.string();
#endif
}

// 项目/产物内相对路径：禁绝对路径、盘符与 `..` 段（同 kernel 判据）。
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
        const std::string_view segment =
            path.substr(start, sep == std::string_view::npos ? std::string_view::npos : sep - start);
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

std::vector<PackageResource> parse_package_resources(const fs::path& toml_path,
                                                     std::string& error) {
    std::vector<PackageResource> resources;
    std::error_code ec;
    if (!fs::exists(toml_path, ec)) {
        return resources;
    }
    std::ifstream file(toml_path);
    if (!file) {
        error = "无法读取 " + toml_path.string();
        return resources;
    }
    std::string line;
    std::size_t line_number = 0;
    bool in_resources = false;
    auto set_field = [&](PackageResource& entry, std::string_view key, std::string_view value) {
        if (key != "src" && key != "dest") {
            error = "line " + std::to_string(line_number) +
                    ": package.resources 未知键 " + std::string(key);
            return false;
        }
        const std::string path = unquote(trim(value));
        if (!is_inside_relative_path(path)) {
            error = "line " + std::to_string(line_number) + ": " + std::string(key) + " '" + path +
                    "' 需为相对路径（禁绝对路径/盘符/`..` 段）";
            return false;
        }
        (key == "src" ? entry.src : entry.dest) = path;
        return true;
    };
    while (std::getline(file, line)) {
        ++line_number;
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed.front() == '#') {
            continue;
        }
        if (trimmed.starts_with("[[")) {
            in_resources = trimmed == "[[package.resources]]";
            if (in_resources) {
                resources.emplace_back();
            }
            continue;
        }
        if (trimmed.front() == '[') {
            in_resources = false;
            continue;
        }
        if (!in_resources) {
            continue;
        }
        if (!error.empty()) {
            return resources;
        }
        const std::size_t equals = trimmed.find('=');
        if (equals == std::string::npos) {
            error = "line " + std::to_string(line_number) + ": 缺少 '='";
            return resources;
        }
        if (resources.empty()) {
            error = "line " + std::to_string(line_number) +
                    ": [package] 键值出现在 [[package.resources]] 之前";
            return resources;
        }
        if (!set_field(resources.back(), trim(std::string_view(trimmed).substr(0, equals)),
                       strip_comment(trim(std::string_view(trimmed).substr(equals + 1))))) {
            return resources;
        }
    }
    for (std::size_t i = 0; i < resources.size(); ++i) {
        if (resources[i].src.empty() || resources[i].dest.empty()) {
            error = "package.resources 条目缺 " + std::string(resources[i].src.empty() ? "src"
                                                                                        : "dest");
            resources.clear();
            return resources;
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (resources[j].dest == resources[i].dest) {
                error = "package.resources dest 重复 '" + resources[i].dest + "'";
                resources.clear();
                return resources;
            }
        }
    }
    return resources;
}

int copy_package_resources(const fs::path& project, const fs::path& app_dir,
                           const std::vector<PackageResource>& resources) {
    int failures = 0;
    std::error_code ec;
    for (const PackageResource& resource : resources) {
        fs::path source = project / utf8_path(resource.src);
        std::string dest_name = resource.dest;
#if defined(_WIN32)
        // Win 下 cmake 产物带 .exe：无扩展名声明自动命中/补齐（同内容跨平台一份配置）。
        bool source_is_exe = resource.src.ends_with(".exe");
        if (!fs::exists(source, ec) && !source_is_exe) {
            const fs::path with_exe = project / utf8_path(resource.src + ".exe");
            if (fs::exists(with_exe, ec)) {
                source = with_exe;
                source_is_exe = true;
            }
        }
        if (source_is_exe && !dest_name.ends_with(".exe")) {
            dest_name += ".exe";
        }
#endif
        if (!fs::exists(source, ec)) {
            std::cerr << "fns: package resource 源文件不存在: " << resource.src << "\n";
            ++failures;
            continue;
        }
        const fs::path target = app_dir / utf8_path(dest_name);
        fs::create_directories(target.parent_path(), ec);
        fs::copy_file(source, target, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            std::cerr << "fns: package resource 拷贝失败: " << utf8_display(target) << "（"
                      << ec.message() << "）\n";
            ++failures;
            continue;
        }
#if !defined(_WIN32)
        ::chmod(target.c_str(), 0755);
#endif
        std::cout << "fns: packaged " << dest_name << " -> " << utf8_display(target) << "\n";
    }
    return failures;
}

}  // namespace fns::cli
