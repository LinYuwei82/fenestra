#include "cli_common.h"

#include <cctype>
#include <cstdlib>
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

}  // namespace fns::cli
