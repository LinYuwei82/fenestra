#include "fns/kernel/plugin_install.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "fns/kernel/plugin.h"
#include "fns/kernel/plugin_manifest.h"
#include "fns/kernel/version.h"

namespace fns::kernel {
namespace {

int current_pid() {
#if defined(_WIN32)
    return _getpid();
#else
    return static_cast<int>(getpid());
#endif
}

std::string unique_suffix() {
    static std::atomic<unsigned> counter{0};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::to_string(now) + "-" + std::to_string(counter.fetch_add(1)) + "-" +
           std::to_string(current_pid());
}

SemanticVersion host_semantic_version() {
    const auto parsed = parse_semantic_version(kVersionString);
    return parsed.value_or(SemanticVersion{kVersionMajor, kVersionMinor, kVersionPatch});
}

// 暂存计划：源侧文件存在时复制到目标目录，随后原子替换；否则移除目标侧文件。
struct StagedFile {
    std::filesystem::path target;
    std::filesystem::path source;
    std::filesystem::path staged;
    bool copy = false;
};

std::filesystem::path with_suffix(const std::filesystem::path& path, std::string_view suffix) {
    std::filesystem::path out = path;
    out += std::string(suffix);
    return out;
}

std::filesystem::path temp_path(const std::filesystem::path& target, std::string_view tag,
                                std::string_view nonce) {
    std::filesystem::path out = target;
    out += "." + std::string(tag) + "-" + std::string(nonce);
    return out;
}

PluginInstallResult make_error(PluginInstallStatus status, std::string message) {
    PluginInstallResult result;
    result.status = status;
    result.message = std::move(message);
    return result;
}

// Windows 卸载动态库后映射可能短暂残留，替换/回滚对共享冲突做有限重试。
bool rename_with_retry(const std::filesystem::path& from, const std::filesystem::path& to) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        std::error_code ec;
        std::filesystem::rename(from, to, ec);
        if (!ec) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

void remove_with_retry(const std::filesystem::path& path) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        std::error_code ec;
        if (std::filesystem::remove(path, ec) || !std::filesystem::exists(path, ec)) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void remove_staged(std::vector<StagedFile>& files) {
    for (const StagedFile& file : files) {
        if (!file.staged.empty()) {
            remove_with_retry(file.staged);
        }
    }
}

}  // namespace

PluginInstallResult install_plugin(const PluginInstallOptions& options) {
    if (options.source.empty() || options.target.empty()) {
        return make_error(PluginInstallStatus::InvalidArgument, "source 与 target 不能为空");
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(options.source, ec)) {
        return make_error(PluginInstallStatus::InvalidArgument, "源插件文件不存在");
    }
    std::filesystem::path parent = options.target.parent_path();
    if (parent.empty()) {
        parent = ".";
    }
    if (!std::filesystem::is_directory(parent, ec)) {
        return make_error(PluginInstallStatus::IoError, "目标目录不存在");
    }
    ec.clear();
    if (std::filesystem::equivalent(options.source, options.target, ec)) {
        return make_error(PluginInstallStatus::InvalidArgument, "source 与 target 指向同一文件");
    }

    // 先验签再看清单：未通过策略的文件不会进入安装流程。
    const auto check = verify_plugin_signature(options.source, options.signature);
    if (!check.ok()) {
        return make_error(PluginInstallStatus::SignatureRejected, "signature: " + check.message);
    }
    const std::filesystem::path source_manifest = plugin_manifest_path(options.source);
    ec.clear();
    if (options.install_manifest && std::filesystem::exists(source_manifest, ec)) {
        const auto manifest = load_plugin_manifest(source_manifest);
        if (!manifest) {
            return make_error(PluginInstallStatus::ManifestRejected,
                              "manifest: " + manifest.error().to_string());
        }
        const auto compat = check_plugin_compatibility(*manifest, kPluginAbiVersion,
                                                       host_semantic_version());
        if (!compat.compatible) {
            return make_error(PluginInstallStatus::ManifestRejected, "manifest: " + compat.message);
        }
    }

    const std::string nonce = unique_suffix();
    std::vector<StagedFile> files;
    auto plan = [&](const std::filesystem::path& target, const std::filesystem::path& source,
                    bool enabled) {
        StagedFile file;
        file.target = target;
        file.source = source;
        ec.clear();
        file.copy = enabled && std::filesystem::is_regular_file(source, ec);
        if (file.copy) {
            file.staged = temp_path(target, "new", nonce);
        }
        files.push_back(std::move(file));
    };
    // 侧车文件先于插件本体替换，保证新二进制出现时签名与清单一并就位。
    if (options.install_manifest) {
        plan(plugin_manifest_path(options.target), source_manifest, true);
    }
    plan(with_suffix(options.target, ".sig"), with_suffix(options.source, ".sig"), true);
    plan(options.target, options.source, true);

    for (const StagedFile& file : files) {
        if (!file.copy) {
            continue;
        }
        std::filesystem::copy_file(file.source, file.staged,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            remove_staged(files);
            return make_error(PluginInstallStatus::IoError,
                              "无法暂存 " + file.target.string() + ": " + ec.message());
        }
    }

    PluginInstallResult result;
    result.status = PluginInstallStatus::Installed;
    for (const StagedFile& file : files) {
        PluginInstallEntry entry;
        entry.path = file.target;
        ec.clear();
        if (std::filesystem::exists(file.target, ec)) {
            entry.backup = temp_path(file.target, "bak", nonce);
            if (!rename_with_retry(file.target, entry.backup)) {
                rollback_plugin_install(result);
                remove_staged(files);
                return make_error(PluginInstallStatus::IoError,
                                  "无法备份 " + file.target.string());
            }
            entry.had_previous = true;
        }
        result.entries.push_back(entry);
        if (!file.copy) {
            continue;
        }
        if (!rename_with_retry(file.staged, file.target)) {
            rollback_plugin_install(result);
            remove_staged(files);
            return make_error(PluginInstallStatus::IoError,
                              "无法替换 " + file.target.string());
        }
    }
    return result;
}

void rollback_plugin_install(const PluginInstallResult& result) {
    for (auto it = result.entries.rbegin(); it != result.entries.rend(); ++it) {
        if (it->had_previous) {
            (void)rename_with_retry(it->backup, it->path);
        } else {
            remove_with_retry(it->path);
        }
    }
}

void finalize_plugin_install(const PluginInstallResult& result) {
    for (const PluginInstallEntry& entry : result.entries) {
        if (entry.had_previous) {
            remove_with_retry(entry.backup);
        }
    }
}

}  // namespace fns::kernel
