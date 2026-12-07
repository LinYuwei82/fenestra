#include "fns/updater/apply.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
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
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "apply_detail.h"
#include "fns/updater/error.h"

namespace fns::updater {
namespace {

namespace fs = std::filesystem;

constexpr const char* kOldSuffix = ".old";
constexpr const char* kNewSuffix = ".new";

// 回滚与收尾用的静默清理：失败不覆盖主错误（半截暂存目录留在原地也比改写错误码诚实）。
void remove_quiet(const fs::path& path) {
    std::error_code ec;
    fs::remove_all(path, ec);
}

#if defined(__APPLE__)  // 下面三件只服务 .app bundle 交换；Linux 无 zip 落地路径，留着会撞 -Wunused-function
// 直接 spawn 并等待（不经 shell）：参数数组交给 execv，路径里的引号／$／反引号都不参与解析。
// 返回 false＝没跑起来或退出码非 0。
bool run_and_wait(const std::vector<char*>& argv) {
    pid_t child = 0;
    if (::posix_spawnp(&child, argv[0], nullptr, nullptr, argv.data(), environ) != 0) {
        return false;
    }
    int status = 0;
    if (::waitpid(child, &status, 0) < 0) {
        return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// 当前可执行文件路径（_NSGetExecutablePath 报告的缓冲长度含收尾 \0，按 C 串再截一次）。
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

// 从可执行文件路径逐级向上定位 .app bundle。
fs::path locate_bundle(const fs::path& executable, std::error_code& ec) {
    for (fs::path dir = executable; !dir.empty(); dir = dir.parent_path()) {
        if (dir.extension() == ".app") {
            return dir;
        }
        if (dir == dir.parent_path()) {
            break;  // 已到根，防自环
        }
    }
    ec = std::make_error_code(std::errc::no_such_file_or_directory);
    return {};
}
#endif  // defined(__APPLE__)

}  // namespace

namespace detail {

std::expected<fs::path, UpdateError> replace_appimage(const fs::path& package,
                                                      const fs::path& current) {
    std::error_code ec;
    if (!fs::is_regular_file(current, ec)) {
        return std::unexpected(UpdateError::IoError);
    }

    const fs::path staged = current.string() + kNewSuffix;
    const fs::path backup = current.string() + kOldSuffix;
    remove_quiet(staged);
    remove_quiet(backup);

    // 先复制到同目录再 rename：跨卷的 copy＋rename 不是原子交换，会把应用摘掉。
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
        // 回滚：宁可安装失败，也不能让应用凭空消失。
        std::error_code rollback_ec;
        fs::rename(backup, current, rollback_ec);
        return std::unexpected(UpdateError::IoError);
    }
    return current;
}

std::expected<fs::path, UpdateError> replace_tree(const fs::path& package,
                                                  const fs::path& install_root) {
    std::error_code ec;
    if (!fs::is_directory(package, ec)) {
        return std::unexpected(UpdateError::IoError);
    }

    const fs::path staging = install_root.string() + kNewSuffix;
    const fs::path backup = install_root.string() + kOldSuffix;
    remove_quiet(staging);
    remove_quiet(backup);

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
std::expected<fs::path, UpdateError> swap_app_bundle(const fs::path& package,
                                                     const fs::path& current_bundle) {
    std::error_code ec;
    if (current_bundle.extension() != ".app" || !fs::is_directory(current_bundle, ec)) {
        return std::unexpected(UpdateError::IoError);
    }

    // 暂存放 bundle 同级：跨卷 rename 不原子。
    const fs::path staging = current_bundle.parent_path() / ".fns_update_staging";
    remove_quiet(staging);
    fs::create_directories(staging, ec);
    if (ec) {
        return std::unexpected(UpdateError::IoError);
    }

    // ditto 保留扩展属性与代码签名资源；参数数组直调，不进 shell。
    std::vector<char*> argv{const_cast<char*>("/usr/bin/ditto"), const_cast<char*>("-x"),
                            const_cast<char*>("-k"), const_cast<char*>(package.c_str()),
                            const_cast<char*>(staging.c_str()), nullptr};
    if (!run_and_wait(argv)) {
        remove_quiet(staging);
        return std::unexpected(UpdateError::IoError);
    }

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

}  // namespace detail

namespace {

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
            // 注入路径：命令串按「引号后的包路径 + 空格 + silent_args」拼装，
            // 用例据此钉住透传形态（silent_args 原样，不逐参数重引号）。
            std::string command = "\"" + package.string() + "\"";
            if (!options_.silent_args.empty()) {
                command += " ";
                command += options_.silent_args;
            }
            code = options_.runner(command);
        } else {
#if defined(_WIN32)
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
        // rc==0 不构成安装成功的证据——装后校验为准。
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
    // 确认与脏数据保存在闸门里做完；否决＝根本没进入 apply。
    if (!strategy.pre_apply(package_path)) {
        return std::unexpected(UpdateError::Cancelled);
    }
    return strategy.apply(package_path);
}

bool relaunch(const fs::path& executable, const std::vector<std::string>& argv) {
#if defined(_WIN32)
    std::wstring command_line = detail::quote_windows_arg(executable.native());
    for (const std::string& arg : argv) {
        command_line += L' ';
        command_line += detail::quote_windows_arg(detail::utf8_to_wide(arg));
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // bInheritHandles＝FALSE：单实例互斥体一期内核对象不随重启继承（宿主须已让位）。
    if (::CreateProcessW(executable.c_str(), command_line.data(), nullptr, nullptr, FALSE,
                         DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &startup,
                         &process) == FALSE) {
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
    // execv 成功不返回；回到这里即失败，调用方继续自己的退出路径。
    return ::execv(exe.c_str(), const_cast<char* const*>(args.data())) == 0;
#endif
}

}  // namespace fns::updater
