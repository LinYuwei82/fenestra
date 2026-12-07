#include "fns/updater_back/apply.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "apply_detail.h"

namespace fns::updater_back {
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

std::expected<fs::path, UpdateError> detail::replace_tree(const fs::path& package,
                                                          const fs::path& install_root) {
    std::error_code ec;
    if (!fs::is_directory(package, ec)) {
        return std::unexpected(UpdateError::IoError);
    }

    const fs::path staging = install_root.string() + kNewSuffix;
    const fs::path backup = install_root.string() + kOldSuffix;
    remove_quiet(staging);
    remove_quiet(backup);

    // 复制整树到目标同级目录，保证随后的 rename 不跨卷。
    const auto parent = install_root.parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
        if (ec) {
            return std::unexpected(UpdateError::IoError);
        }
    }
    fs::copy(package, staging, fs::copy_options::recursive | fs::copy_options::overwrite_existing,
             ec);
    if (ec) {
        remove_quiet(staging);
        return std::unexpected(UpdateError::IoError);
    }

    const bool had_root = fs::exists(install_root, ec);
    if (ec) {
        remove_quiet(staging);
        return std::unexpected(UpdateError::IoError);
    }
    if (had_root) {
        fs::rename(install_root, backup, ec);
        if (ec) {
            remove_quiet(staging);
            return std::unexpected(UpdateError::IoError);
        }
    }
    fs::rename(staging, install_root, ec);
    if (ec) {
        if (had_root) {
            std::error_code rollback_ec;
            fs::rename(backup, install_root, rollback_ec);
        }
        remove_quiet(staging);
        return std::unexpected(UpdateError::IoError);
    }
    return install_root;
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

namespace {

// 命令行参数加双引号；内嵌双引号转义，避免路径被拆分成多个参数。
std::string quote_arg(const std::string& arg) {
    std::string out = "\"";
    for (char c : arg) {
        if (c == '"') {
            out += "\\\"";
        } else {
            out += c;
        }
    }
    out += '"';
    return out;
}

class GreenTreeStrategy final : public ApplyStrategy {
   public:
    explicit GreenTreeStrategy(fs::path install_root) : install_root_(std::move(install_root)) {}

    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        return detail::replace_tree(package, install_root_);
    }

   private:
    fs::path install_root_;
};

class NsisStrategy final : public ApplyStrategy {
   public:
    explicit NsisStrategy(NsisOptions options) : options_(std::move(options)) {}

    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        std::error_code ec;
        if (!fs::is_regular_file(package, ec)) {
            return std::unexpected(UpdateError::IoError);
        }
        int code = 0;
        if (options_.runner) {
            std::string command = quote_arg(package.string());
            if (!options_.silent_args.empty()) {
                command += " ";
                command += options_.silent_args;
            }
            code = options_.runner(command);
        } else {
#if defined(_WIN32)
            // 默认执行路径（fenestra#17）：PE 判定 + CreateProcessW 真进程等待，
            // 杜绝经 cmd.exe 的关联程序打开假成功；非零退出码维持 IoError 口径。
            auto spawned = detail::run_silent_installer(package, options_.silent_args,
                                                         options_.wait_timeout);
            if (!spawned) {
                return std::unexpected(spawned.error());
            }
            code = *spawned;
#else
            return std::unexpected(UpdateError::ApplyUnsupported);
#endif
        }
        if (code != 0) {
            return std::unexpected(UpdateError::IoError);
        }
        // rc==0 不构成安装成功证据——装后校验为准（fenestra#17 §4.2）。
        return detail::verify_installed(options_);
    }

   private:
    NsisOptions options_;
};

class AppBundleStrategy final : public ApplyStrategy {
   public:
    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
#if defined(__APPLE__)
        std::error_code exe_ec;
        const fs::path executable = current_executable(exe_ec);
        if (exe_ec) {
            return std::unexpected(UpdateError::IoError);
        }
        const fs::path bundle = locate_bundle(executable, exe_ec);
        if (exe_ec) {
            return std::unexpected(UpdateError::ApplyUnsupported);
        }
        return detail::swap_app_bundle(package, bundle);
#else
        (void)package;
        return std::unexpected(UpdateError::ApplyUnsupported);
#endif
    }
};

class AppImageStrategy final : public ApplyStrategy {
   public:
    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
#if defined(_WIN32) || defined(__APPLE__)
        (void)package;
        return std::unexpected(UpdateError::ApplyUnsupported);
#else
        const char* self = std::getenv("APPIMAGE");
        if (self == nullptr || *self == '\0') {
            return std::unexpected(UpdateError::ApplyUnsupported);
        }
        return detail::replace_appimage(package, fs::path(self));
#endif
    }
};

}  // namespace

std::unique_ptr<ApplyStrategy> make_green_tree_strategy(fs::path install_root) {
    return std::make_unique<GreenTreeStrategy>(std::move(install_root));
}

std::unique_ptr<ApplyStrategy> make_nsis_strategy(NsisOptions options) {
    return std::make_unique<NsisStrategy>(std::move(options));
}

std::unique_ptr<ApplyStrategy> make_app_bundle_strategy() {
    return std::make_unique<AppBundleStrategy>();
}

std::unique_ptr<ApplyStrategy> make_appimage_strategy() {
    return std::make_unique<AppImageStrategy>();
}

std::expected<fs::path, UpdateError> apply_update(const fs::path& package_path,
                                                  ApplyStrategy& strategy) {
    std::error_code ec;
    if (!fs::exists(package_path, ec)) {
        return std::unexpected(UpdateError::IoError);
    }
    // §13.2：可取消的确认/保存在 pre_apply 完成；返回 false 即中止，未进入 apply。
    if (!strategy.pre_apply(package_path)) {
        return std::unexpected(UpdateError::Cancelled);
    }
    return strategy.apply(package_path);
}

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

// UTF-8 → UTF-16 与命令行引号工具已迁 updater-back/src/apply_win.cpp（detail 命名空间），
// relaunch 与 NSIS 默认执行路径共用（fenestra#17 拆分，守 500 行闸门）。

bool relaunch(const fs::path& executable, const std::vector<std::string>& argv) {
#if defined(_WIN32)
    // §13.1：CreateProcessW 拉起新进程后由本函数 ExitProcess 终止当前进程，
    // 与 POSIX execv"成功不返回"语义对齐；bInheritHandles=FALSE 确保单实例
    // 互斥体/管道等内核对象不被继承。调用前应用须已让位（release_single_instance）。
    std::wstring command_line = detail::quote_windows_arg(executable.native());
    for (const std::string& arg : argv) {
        command_line += L' ';
        command_line += detail::quote_windows_arg(detail::utf8_to_wide(arg));
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL spawned = ::CreateProcessW(executable.c_str(), command_line.data(), nullptr, nullptr,
                                          FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
                                          nullptr, nullptr, &startup, &process);
    if (spawned == FALSE) {
        return false;
    }
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
    ::ExitProcess(0);
    return true;  // 不可达：ExitProcess 不返回。
#else
    std::vector<const char*> args;
    args.reserve(argv.size() + 2);
    const std::string exe = executable.native();
    args.push_back(exe.c_str());
    for (const std::string& arg : argv) {
        args.push_back(arg.c_str());
    }
    args.push_back(nullptr);
    // execv 成功不返回；仅在启动失败时回到调用方。
    return ::execv(exe.c_str(), const_cast<char* const*>(args.data())) == 0;
#endif
}

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
bool relaunch(const fs::path& executable) { return relaunch(executable, {}); }
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

}  // namespace fns::updater_back
