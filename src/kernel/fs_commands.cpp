// 内置文件系统命令集：fs.read / fs.write / fs.list。
// 能力校验在网关（ipc_bridge 按 descriptor.capability + CapabilityPolicy），
// 这里只做路径白名单与读写上限；错误 detail 遵循诊断三要素。
#include "fns/kernel/fs_commands.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#include "fns/command_runtime.h"
#include "fns/kernel/log.h"
#include "fs_commands_io.h"
#include "json_text.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace fns::kernel {

using namespace fs_detail;

namespace {

namespace fs = std::filesystem;

// fs.stat 的最小契约：payload 只允许一个 path 成员。
// 返回首个多余字段名（如 list/entries/recursive），没有多余字段时返回 nullopt。
// 调用前须已通过 Value::parse，保证 JSON 语法合法，这里只做顶层成员名扫描。
std::optional<std::string> first_extra_field(std::string_view payload) {
    using namespace fns::detail;
    std::size_t pos = 0;
    skip_ws(payload, pos);
    if (pos >= payload.size() || payload[pos] != '{') {
        return std::nullopt;  // 非对象交给 require<std::string>("path") 报类型错
    }
    ++pos;
    while (true) {
        skip_ws(payload, pos);
        if (pos < payload.size() && payload[pos] == '}') {
            return std::nullopt;
        }
        std::string name;
        if (!parse_string(payload, pos, name)) {
            return std::nullopt;
        }
        skip_ws(payload, pos);
        if (pos >= payload.size() || payload[pos] != ':') {
            return std::nullopt;
        }
        ++pos;
        if (!skip_value(payload, pos)) {
            return std::nullopt;
        }
        if (name != "path") {
            return name;
        }
        skip_ws(payload, pos);
        if (pos < payload.size() && payload[pos] == ',') {
            ++pos;
            continue;
        }
        return std::nullopt;
    }
}

// Unix 毫秒时间戳；路径不存在或状态查询失败时返回 0。
// 用平台 stat 而不是 file_time_type→system_clock 转换：Apple libc++ 的
// file_clock 互转支持滞后，直接取原生时间戳更可移植。
std::int64_t file_mtime_ms(const fs::path& path) {
#if defined(_WIN32)
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        return 0;
    }
    ULARGE_INTEGER stamp;
    stamp.LowPart = data.ftLastWriteTime.dwLowDateTime;
    stamp.HighPart = data.ftLastWriteTime.dwHighDateTime;
    // FILETIME 从 1601-01-01 起、单位 100ns；换到 Unix 纪元后转毫秒。
    constexpr std::uint64_t kUnixEpoch100ns = 116444736000000000ULL;
    if (stamp.QuadPart < kUnixEpoch100ns) {
        return 0;
    }
    return static_cast<std::int64_t>((stamp.QuadPart - kUnixEpoch100ns) / 10000ULL);
#else
    struct ::stat info{};
    if (::stat(path.c_str(), &info) != 0) {
        return 0;
    }
#if defined(__APPLE__)
    const auto& mtime = info.st_mtimespec;
#else
    const auto& mtime = info.st_mtim;
#endif
    return static_cast<std::int64_t>(mtime.tv_sec) * 1000 +
           static_cast<std::int64_t>(mtime.tv_nsec) / 1000000;
#endif
}

// 单路径状态查询：只回答存在性、文件/目录类型、大小与 mtime，绝不返回子项，
// 因此不能替代 fs.list；payload 出现任何附加字段都按枚举请求拒绝。
CommandResult fs_stat(const FsOptions& options, std::string_view payload) {
    if (!fns::Value::parse(payload)) {
        return std::unexpected(invalid_payload("payload 不是合法 JSON"));
    }
    if (const auto extra = first_extra_field(payload)) {
        return std::unexpected(
            CommandError{Status::InvalidArgument,
                         "fs.stat 只接受单路径查询：payload 仅允许 {\"path\":\"...\"}，"
                         "不支持附加字段 '" +
                             *extra + "'（目录枚举须使用独立授权的 fs.list）。"});
    }

    const auto path = parse_and_resolve(options, payload);
    if (!path) {
        return std::unexpected(path.error());
    }

    std::error_code ec;
    const bool exists = fs::exists(*path, ec);
    if (ec) {
        return std::unexpected(CommandError{
            Status::Failed, "无法查询 '" + path_to_utf8(*path) + "' 是否存在：" + ec.message() +
                                "。修复：确认进程对该路径及父目录有访问权限。"});
    }

    std::string type = "none";
    std::uintmax_t size = 0;
    std::int64_t mtime = 0;
    if (exists) {
        std::error_code type_ec;
        if (fs::is_directory(*path, type_ec)) {
            type = "dir";
        } else if (fs::is_regular_file(*path, type_ec)) {
            type = "file";
            size = fs::file_size(*path, type_ec);
            if (type_ec) {
                size = 0;
            }
        } else {
            type = "other";
        }
        mtime = file_mtime_ms(*path);
    }

    return "{\"path\":\"" + json_escape(path_to_utf8(*path)) +
           "\",\"exists\":" + (exists ? "true" : "false") + ",\"type\":\"" + type +
           "\",\"size\":" + std::to_string(size) + ",\"mtime\":" + std::to_string(mtime) + "}";
}

CommandResult fs_list(const FsOptions& options, std::string_view payload) {
    const auto path = parse_and_resolve(options, payload);
    if (!path) {
        return std::unexpected(path.error());
    }

    std::error_code ec;
    if (!fs::is_directory(*path, ec)) {
        return std::unexpected(CommandError{
            Status::NotFound,
            "目录不存在：'" + path_to_utf8(*path) + "'。修复：确认路径位于 FsOptions::roots 内。"});
    }

    std::string entries;
    std::size_t count = 0;
    bool truncated = false;
    for (const fs::directory_entry& entry : fs::directory_iterator(*path, ec)) {
        if (ec) {
            break;
        }
        if (count >= options.max_list_entries) {
            truncated = true;
            break;
        }
        std::error_code entry_ec;
        const bool is_dir = entry.is_directory(entry_ec);
        const std::uintmax_t size = is_dir ? 0 : entry.file_size(entry_ec);
        if (count > 0) {
            entries += ",";
        }
        entries += "{\"name\":\"" + json_escape(path_to_utf8(entry.path().filename())) +
                   "\",\"type\":\"" + (is_dir ? "dir" : "file") +
                   "\",\"size\":" + std::to_string(entry_ec ? 0 : size) + "}";
        ++count;
    }

    return "{\"path\":\"" + json_escape(path_to_utf8(*path)) +
           "\",\"truncated\":" + (truncated ? "true" : "false") + ",\"entries\":[" + entries + "]}";
}

}  // namespace

int register_fs_commands(CommandRegistry& registry, const FsOptions& options) {
    // 处理器生命周期长于本调用：options 由 shared_ptr 持有，避免悬垂引用。
    const auto opts = std::make_shared<FsOptions>(options);
    auto add_command = [&registry, opts](const char* name, const char* capability,
                                         CommandHandler handler) {
        CommandDescriptor descriptor;
        descriptor.name = name;
        descriptor.capability = capability;
        descriptor.exec_on = ExecOn::Worker;
        descriptor.timeout_ms = 30000;
        descriptor.serial = true;  // 同名串行：避免并发写同一文件
        descriptor.handler = std::move(handler);
        return registry.add(std::move(descriptor));
    };

    int registered = 0;
    if (add_command("fs.read", "fs.read",
                    [opts](std::string_view payload) { return fs_read(*opts, payload); })) {
        ++registered;
    }
    if (add_command("fs.write", "fs.write",
                    [opts](std::string_view payload) { return fs_write(*opts, payload); })) {
        ++registered;
    }
    if (add_command("fs.write_atomic", "fs.write_atomic",
                    [opts](std::string_view payload) { return fs_write_atomic(*opts, payload); })) {
        ++registered;
    }
    if (add_command("fs.stat", "fs.stat",
                    [opts](std::string_view payload) { return fs_stat(*opts, payload); })) {
        ++registered;
    }
    if (add_command("fs.list", "fs.list",
                    [opts](std::string_view payload) { return fs_list(*opts, payload); })) {
        ++registered;
    }
    return registered;
}

}  // namespace fns::kernel
