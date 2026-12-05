#include "x11_autostart_gtk.h"

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace fns::kernel::gtk_detail {
namespace {

namespace fs = std::filesystem;

// app_id → 桌面项文件名安全闸：空/超长/路径分隔/控制字符/`..` 一律拒绝，
// 不让配置值决定落盘位置（非法值 set 回 InvalidArgument、enabled 回 nullopt）。
bool is_safe_app_id(std::string_view app_id) {
    if (app_id.empty() || app_id.size() > 128 || app_id.find("..") != std::string_view::npos) {
        return false;
    }
    for (const char c : app_id) {
        const auto raw = static_cast<unsigned char>(c);
        if (raw < 0x20 || raw == 0x7F || c == '/' || c == '\\' || c == ':') {
            return false;
        }
    }
    return true;
}

// autostart 桌面项路径：$XDG_CONFIG_HOME/autostart/<app_id>.desktop，
// 回退 $HOME/.config（protocol_registration 的 linux 目录读取同口径）。
// 环境变量全缺失返回空 path（无从落盘）。
std::filesystem::path autostart_file(const std::string& app_id) {
    std::filesystem::path config_dir;
    if (const char* xdg_home = std::getenv("XDG_CONFIG_HOME");
        xdg_home != nullptr && *xdg_home != '\0') {
        config_dir = std::filesystem::path(xdg_home);
    } else if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        config_dir = std::filesystem::path(home) / ".config";
    } else {
        return {};
    }
    return config_dir / "autostart" / (app_id + ".desktop");
}

// 本进程可执行文件绝对路径（/proc/self/exe 解链）；失败返回空串。
std::string current_exe_path() {
    std::error_code ec;
    const std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::string{} : exe.string();
}

// XDG 桌面项 Exec 值引用：路径含空白时按规范加双引号，否则裸写。
std::string quote_exec_token(std::string_view path) {
    if (path.find_first_of(" \t") == std::string_view::npos) {
        return std::string(path);
    }
    return "\"" + std::string(path) + "\"";
}

// 桌面项内容（XDG Desktop Entry）：Exec＝本 exe（按引用规则）＋ extra_args。
std::string desktop_entry_content(const std::string& app_id, const std::string& exe,
                                  std::string_view extra_args) {
    std::string exec = quote_exec_token(exe);
    if (!extra_args.empty()) {
        exec += ' ';
        exec.append(extra_args);
    }
    std::string out;
    out += "[Desktop Entry]\n";
    out += "Type=Application\n";
    out += "Name=" + app_id + "\n";
    out += "Exec=" + exec + "\n";
    out += "Terminal=false\n";
    out += "X-GNOME-Autostart-enabled=true\n";
    out += "Hidden=false\n";
    return out;
}

// 从 Exec 值提取首个 token（引号感知），用于回读比对。
bool exec_line_points_to(std::string_view value, const std::string& exe) {
    const std::size_t start = value.find_first_not_of(" \t");
    if (start == std::string_view::npos) {
        return false;
    }
    value = value.substr(start);
    std::string token;
    if (value.front() == '"') {
        const std::size_t closing = value.find('"', 1);
        if (closing == std::string_view::npos) {
            return false;  // 引号不闭合：非框架写入形态，按不指向本 exe 处理。
        }
        token = std::string(value.substr(1, closing - 1));
    } else {
        const std::size_t space = value.find(' ');
        token = std::string(space == std::string_view::npos ? value : value.substr(0, space));
    }
    return token == exe;
}

}  // namespace

Status XdgAutostart::set(bool enable, std::string_view extra_args) const {
    if (!is_safe_app_id(app_id_)) {
        return Status::InvalidArgument;
    }
    const std::filesystem::path file = autostart_file(app_id_);
    if (file.empty()) {
        return Status::Failed;  // HOME/XDG_CONFIG_HOME 皆缺失：无用户配置目录可写。
    }
    if (!enable) {
        // 删除幂等：文件不存在不算失败（卸载零残余判据）。
        std::error_code ec;
        std::filesystem::remove(file, ec);
        return !ec ? Status::Ok : Status::Failed;
    }
    const std::string exe = current_exe_path();
    if (exe.empty()) {
        return Status::Failed;  // 拿不到自身绝对路径不写半截 Exec，不假装成功。
    }
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (ec) {
        return Status::Failed;
    }
    // 临时文件 + rename 原子替换（StateStore::save 同款纪律）：桌面环境随时
    // 可能扫描该目录，不留半写窗口。
    std::filesystem::path temp = file;
    temp += ".tmp";
    {
        std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
        if (!stream) {
            return Status::Failed;
        }
        stream << desktop_entry_content(app_id_, exe, extra_args);
        stream.flush();
        if (!stream) {
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            return Status::Failed;
        }
    }
    std::filesystem::rename(temp, file, ec);
    if (ec) {
        // 目标已存在导致 rename 失败的平台差异：先删再重命名，仍失败保留错误。
        std::filesystem::remove(file, ec);
        ec.clear();
        std::filesystem::rename(temp, file, ec);
    }
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
    }
    return !ec ? Status::Ok : Status::Failed;
}

std::optional<bool> XdgAutostart::enabled() const {
    if (!is_safe_app_id(app_id_)) {
        return std::nullopt;
    }
    const std::filesystem::path file = autostart_file(app_id_);
    if (file.empty()) {
        return std::nullopt;
    }
    std::error_code ec;
    const bool exists = std::filesystem::exists(file, ec);
    if (ec) {
        return std::nullopt;
    }
    if (!exists) {
        return false;  // 文件不存在＝未自启（真状态回读，不含缓存）。
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    const std::string exe = current_exe_path();
    if (exe.empty()) {
        return std::nullopt;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.compare(0, 5, "Exec=") == 0) {
            return exec_line_points_to(std::string_view(line).substr(5), exe);
        }
    }
    return false;  // 存在但无 Exec 行：不指向本 exe，如实报 false。
}

}  // namespace fns::kernel::gtk_detail
