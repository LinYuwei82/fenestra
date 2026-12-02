#include "fns/updater/apply.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <system_error>

#if !defined(_WIN32)
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "apply_detail.h"

namespace fns::updater {
namespace {

namespace fs = std::filesystem;

constexpr const char* kOldSuffix = ".old";
constexpr const char* kNewSuffix = ".new";

// 静默清理：仅用于回滚与收尾，失败不覆盖主错误。
void remove_quiet(const fs::path& path) {
    std::error_code ec;
    fs::remove_all(path, ec);
}

#if defined(__APPLE__)
// 当前可执行文件路径（_NSGetExecutablePath；返回值可能未截断，按 \0 收尾）。
fs::path current_executable(std::error_code& ec) {
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
        ec = std::make_error_code(std::errc::no_buffer_space);
        return {};
    }
    buffer.resize(std::strlen(buffer.c_str()));
    return fs::canonical(fs::path(buffer), ec);
}

// 从可执行文件路径向上定位 .app bundle 目录。
fs::path locate_bundle(const fs::path& executable, std::error_code& ec) {
    for (fs::path dir = executable; !dir.empty(); dir = dir.parent_path()) {
        if (dir.extension() == ".app") {
            return dir;
        }
        if (dir == dir.parent_path()) {
            break;  // 已到根目录
        }
    }
    ec = std::make_error_code(std::errc::no_such_file_or_directory);
    return {};
}

std::string shell_quote(const std::string& arg) {
    std::string out = "'";
    for (char c : arg) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out += c;
        }
    }
    out += "'";
    return out;
}
#endif  // defined(__APPLE__)

}  // namespace

std::expected<fs::path, UpdateError> detail::replace_appimage(const fs::path& package,
                                                              const fs::path& current) {
    std::error_code ec;
    if (!fs::is_regular_file(current, ec)) {
        return std::unexpected(UpdateError::IoError);
    }

    const fs::path staged = current.string() + kNewSuffix;
    const fs::path backup = current.string() + kOldSuffix;
    remove_quiet(staged);
    remove_quiet(backup);

    // 复制到同目录保证 rename 原子性（AppImage 即完整新包，直接落位）。
    fs::copy_file(package, staged, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        return std::unexpected(UpdateError::IoError);
    }
    auto perms = fs::status(staged, ec).permissions();
    if (!ec) {
        fs::permissions(staged, perms | fs::perms::owner_exec, ec);
    }
    if (ec) {
        remove_quiet(staged);
        return std::unexpected(UpdateError::IoError);
    }

    fs::rename(current, backup, ec);
    if (ec) {
        remove_quiet(staged);
        return std::unexpected(UpdateError::IoError);
    }
    fs::rename(staged, current, ec);
    if (ec) {
        // 回滚：恢复旧文件，避免应用消失。
        std::error_code rollback_ec;
        fs::rename(backup, current, rollback_ec);
        return std::unexpected(UpdateError::IoError);
    }
    return current;
}

#if defined(__APPLE__)
std::expected<fs::path, UpdateError> detail::swap_app_bundle(const fs::path& package,
                                                             const fs::path& current_bundle) {
    std::error_code ec;
    if (current_bundle.extension() != ".app" || !fs::is_directory(current_bundle, ec)) {
        return std::unexpected(UpdateError::IoError);
    }

    // 暂存目录放在 bundle 同级，保证 rename 不跨卷。
    const fs::path staging = current_bundle.parent_path() / ".fns_update_staging";
    remove_quiet(staging);
    fs::create_directories(staging, ec);
    if (ec) {
        return std::unexpected(UpdateError::IoError);
    }

    // ditto 解包 zip（macOS 自带，保留元数据与代码签名资源）。
    const std::string cmd = "/usr/bin/ditto -x -k " + shell_quote(package.string()) + " " +
                            shell_quote(staging.string());
    if (std::system(cmd.c_str()) != 0) {
        remove_quiet(staging);
        return std::unexpected(UpdateError::IoError);
    }

    // 在解包目录顶层寻找 .app bundle。
    fs::path unpacked;
    for (const fs::directory_entry& entry : fs::directory_iterator(staging, ec)) {
        if (ec || !unpacked.empty()) {
            break;
        }
        std::error_code entry_ec;
        if (entry.is_directory(entry_ec) && entry.path().extension() == ".app") {
            unpacked = entry.path();
        }
    }
    if (unpacked.empty()) {
        remove_quiet(staging);
        return std::unexpected(UpdateError::IoError);
    }

    const fs::path backup = current_bundle.string() + kOldSuffix;
    remove_quiet(backup);
    fs::rename(current_bundle, backup, ec);
    if (ec) {
        remove_quiet(staging);
        return std::unexpected(UpdateError::IoError);
    }
    fs::rename(unpacked, current_bundle, ec);
    if (ec) {
        std::error_code rollback_ec;
        fs::rename(backup, current_bundle, rollback_ec);
        remove_quiet(staging);
        return std::unexpected(UpdateError::IoError);
    }
    remove_quiet(staging);
    return current_bundle;
}
#endif  // defined(__APPLE__)

std::expected<fs::path, UpdateError> apply_update(const fs::path& package_path) {
    std::error_code ec;
    if (!fs::exists(package_path, ec)) {
        return std::unexpected(UpdateError::IoError);
    }

#if defined(_WIN32)
    (void)package_path;
    return std::unexpected(UpdateError::ApplyUnsupported);
#elif defined(__APPLE__)
    std::error_code exe_ec;
    const fs::path executable = current_executable(exe_ec);
    if (exe_ec) {
        return std::unexpected(UpdateError::IoError);
    }
    const fs::path bundle = locate_bundle(executable, exe_ec);
    if (exe_ec) {
        return std::unexpected(UpdateError::ApplyUnsupported);
    }
    return detail::swap_app_bundle(package_path, bundle);
#else
    const char* self = std::getenv("APPIMAGE");
    if (self == nullptr || *self == '\0') {
        return std::unexpected(UpdateError::ApplyUnsupported);
    }
    return detail::replace_appimage(package_path, fs::path(self));
#endif
}

bool relaunch(const fs::path& executable) {
#if defined(_WIN32)
    (void)executable;
    return false;
#else
    // execv 成功不返回；仅在启动失败时回到调用方。
    return ::execl(executable.c_str(), executable.c_str(), static_cast<char*>(nullptr)) == 0;
#endif
}

}  // namespace fns::updater
