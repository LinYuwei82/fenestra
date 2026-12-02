// 内置文件系统命令集：fs.read / fs.write / fs.list。
// 能力校验在网关（ipc_bridge 按 descriptor.capability + CapabilityPolicy），
// 这里只做路径白名单与读写上限；错误 detail 遵循诊断三要素。
#include "fns/kernel/fs_commands.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#include "fns/command_runtime.h"
#include "fns/kernel/log.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fns::kernel {
namespace {

namespace fs = std::filesystem;

// Windows 的 fs::path(std::string) 按 ANSI 代码页（简中系统 GBK）解读窄字符串，
// 而框架对命令行/Web 的路径约定是 UTF-8：中文路径经它构造直接抛
// "No mapping for the Unicode character exists in the target multi-byte code
// page"（执行器 catch 后回给前端裸 failed，狗粮 #25 后续实测）。
// 命令边界统一显式按 UTF-8 转换；非法 UTF-8 退回 ACP 构造，让错误沿
// resolve_path/not_found 路径报告而不是抛异常。
fs::path path_from_utf8(std::string_view raw) {
#if defined(_WIN32)
    if (raw.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (size <= 0) {
        return fs::path(std::string(raw));
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), size);
    return fs::path(wide);
#else
    return fs::path(std::string(raw));
#endif
}

// 对称边界：fs::path::string() 在 Windows 按 ACP 窄化，中文路径回给前端即乱码。
std::string path_to_utf8(const fs::path& path) {
#if defined(_WIN32)
    const std::wstring& wide = path.native();
    if (wide.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), size,
                        nullptr, nullptr);
    utf8.resize(utf8.size() - 1);  // WideCharToMultiByte 计入结尾空字符
    return utf8;
#else
    return path.string();
#endif
}

// 解析进白名单：返回 canonical 路径；越界/无法解析时返回 nullopt 并给出 detail。
std::optional<fs::path> resolve_path(const FsOptions& options, std::string_view raw,
                                     std::string& error_detail) {
    if (options.roots.empty()) {
        error_detail =
            "路径被拒绝：未配置可访问目录。修复：注册时在 FsOptions::roots 中加入应用数据目录。";
        return std::nullopt;
    }

    fs::path requested = path_from_utf8(raw);
    if (requested.is_relative()) {
        requested = options.roots.front() / requested;
    }

    // weakly_canonical 展开符号链接与 ".."；目标尚不存在时尾部按原样保留。
    std::error_code ec;
    const fs::path resolved = fs::weakly_canonical(requested, ec);
    if (ec) {
        error_detail = "路径 '" + std::string(raw) + "' 无法解析：" + ec.message();
        return std::nullopt;
    }

    for (const fs::path& root : options.roots) {
        const fs::path canonical_root = fs::weakly_canonical(root, ec);
        if (ec) {
            continue;
        }
        const std::string root_text = path_to_utf8(canonical_root);
        // preferred_separator 在 Windows 是 wchar_t，转 char 后拼接。
        const std::string root_prefix =
            root_text + std::string(1, static_cast<char>(fs::path::preferred_separator));
        const std::string target_text = path_to_utf8(resolved);
        if (target_text == root_text || target_text.rfind(root_prefix, 0) == 0) {
            return resolved;
        }
    }

    error_detail = "路径 '" + std::string(raw) +
                   "' 不在 fs.roots 白名单内。"
                   "修复：把目录加入 FsOptions::roots，或改用白名单内的相对路径。";
    return std::nullopt;
}

CommandError invalid_payload(const std::string& why) {
    return CommandError{Status::InvalidArgument,
                        "fs 命令参数不合法：" + why +
                            " payload 应为 JSON 对象"
                            "（fs.read: {\"path\"}；fs.write: {\"path\",\"content\"}；"
                            "fs.list: {\"path\"}）。"};
}

// 统一入口参数：返回 path 字段并解析进白名单；失败时给出可直接下发的错误。
// 状态码区分：payload 形状问题 → InvalidArgument；路径越界 → Forbidden。
std::expected<fs::path, CommandError> parse_and_resolve(const FsOptions& options,
                                                        std::string_view payload) {
    const auto value = fns::Value::parse(payload);
    if (!value) {
        return std::unexpected(invalid_payload("payload 不是合法 JSON"));
    }
    std::string raw;
    try {
        raw = value->view().require<std::string>("path");
    } catch (const std::exception&) {
        return std::unexpected(invalid_payload("缺少 path 字符串字段"));
    }
    std::string detail;
    const auto path = resolve_path(options, raw, detail);
    if (!path) {
        return std::unexpected(CommandError{Status::Forbidden, detail});
    }
    return *path;
}

std::string read_all(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

CommandResult fs_read(const FsOptions& options, std::string_view payload) {
    const auto path = parse_and_resolve(options, payload);
    if (!path) {
        return std::unexpected(path.error());
    }

    std::error_code ec;
    const fs::file_status status = fs::status(*path, ec);
    if (ec || !fs::is_regular_file(status)) {
        return std::unexpected(
            CommandError{Status::NotFound, "文件不存在或不是普通文件：'" + path_to_utf8(*path) +
                                               "'。修复：确认文件位于 [build] frontend_dir 同级的 "
                                               "FsOptions::roots 白名单目录内。"});
    }

    const std::uintmax_t size = fs::file_size(*path, ec);
    if (ec) {
        return std::unexpected(CommandError{Status::Failed, "无法获取文件大小：" + ec.message()});
    }
    if (size > options.max_read_bytes) {
        return std::unexpected(
            CommandError{Status::InvalidArgument,
                         "文件 " + std::to_string(size) + " 字节超过单次读取上限 " +
                             std::to_string(options.max_read_bytes) +
                             " 字节。修复：调大 FsOptions::max_read_bytes，或改为分块读取。"});
    }

    const std::string content = read_all(*path);
    std::string out = "{\"path\":\"" + json_escape(path_to_utf8(*path)) +
                      "\",\"size\":" + std::to_string(size) + ",\"content\":\"" +
                      json_escape(content) + "\"}";
    return out;
}

CommandResult fs_write(const FsOptions& options, std::string_view payload) {
    const auto value = fns::Value::parse(payload);
    if (!value) {
        return std::unexpected(invalid_payload("payload 不是合法 JSON"));
    }
    std::string raw;
    std::string content;
    try {
        const auto view = value->view();
        raw = view.require<std::string>("path");
        content = view.require<std::string>("content");
    } catch (const std::exception&) {
        return std::unexpected(invalid_payload("缺少 path 或 content 字符串字段"));
    }

    std::string detail;
    const auto path = resolve_path(options, raw, detail);
    if (!path) {
        return std::unexpected(CommandError{Status::Forbidden, detail});
    }

    if (content.size() > options.max_write_bytes) {
        return std::unexpected(
            CommandError{Status::InvalidArgument,
                         "写入内容 " + std::to_string(content.size()) + " 字节超过单次写入上限 " +
                             std::to_string(options.max_write_bytes) +
                             " 字节。修复：调大 FsOptions::max_write_bytes，或改为分块写入。"});
    }

    std::error_code ec;
    fs::create_directories(path->parent_path(), ec);  // 已存在时静默通过
    std::ofstream out(*path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return std::unexpected(
            CommandError{Status::Failed, "无法打开 '" + path_to_utf8(*path) +
                                             "' 写入。修复：确认目录存在且进程对该路径有写权限。"});
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();
    if (!out) {
        return std::unexpected(
            CommandError{Status::Failed, "写入 '" + path_to_utf8(*path) + "' 失败。"});
    }

    return "{\"path\":\"" + json_escape(path_to_utf8(*path)) +
           "\",\"size\":" + std::to_string(content.size()) + "}";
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
    if (add_command("fs.list", "fs.list",
                    [opts](std::string_view payload) { return fs_list(*opts, payload); })) {
        ++registered;
    }
    return registered;
}

}  // namespace fns::kernel
