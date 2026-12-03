// 内置文件系统命令集：fs.read / fs.write / fs.list。
// 能力校验在网关（ipc_bridge 按 descriptor.capability + CapabilityPolicy），
// 这里只做路径白名单与读写上限；错误 detail 遵循诊断三要素。
#include "fns/kernel/fs_commands.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#include "fns/command_runtime.h"
#include "fns/kernel/log.h"
#include "json_text.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fns::kernel {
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
    // 显式长度查询返回的字节数不含结尾 NUL，无需截尾（对照 system.cpp 的 -1 约定）。
    return utf8;
#else
    return path.string();
#endif
}

// 解析进白名单：返回 canonical 路径；越界/无法解析时返回 nullopt 并给出 detail。
// roots 未命中后查对话框临时放行表（temporary_scope，精确路径匹配）；
// 两者都未命中才拒绝。roots 为空且未配置 scope 表时保持 fail-closed。
std::optional<fs::path> resolve_path(const FsOptions& options, std::string_view raw,
                                     std::string& error_detail) {
    if (options.roots.empty() && !options.temporary_scope) {
        error_detail =
            "路径被拒绝：未配置可访问目录。修复：注册时在 FsOptions::roots 中加入应用数据目录。";
        return std::nullopt;
    }

    fs::path requested = path_from_utf8(raw);
    if (requested.is_relative()) {
        if (options.roots.empty()) {
            error_detail = "相对路径 '" + std::string(raw) +
                           "' 被拒绝：FsOptions::roots 为空，相对路径无解析基准。"
                           "修复：配置 roots，或改传绝对路径并经文件对话框选中。";
            return std::nullopt;
        }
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

    // 逐文件临时放行：用户在对话框显式选中过的路径按精确匹配放行。
    if (options.temporary_scope && options.temporary_scope->contains(resolved)) {
        return resolved;
    }

    error_detail = "路径 '" + std::string(raw) +
                   "' 不在 fs.roots 白名单内，也不在对话框临时放行表中。"
                   "修复：把目录加入 FsOptions::roots，或让用户经文件对话框选中该文件"
                   "（需注册时传入 temporary_scope）。";
    return std::nullopt;
}

CommandError invalid_payload(const std::string& why) {
    return CommandError{Status::InvalidArgument,
                        "fs 命令参数不合法：" + why +
                            " payload 应为 JSON 对象"
                            "（fs.read: {\"path\"}；fs.write / fs.write_atomic: "
                            "{\"path\",\"content\"}；fs.stat / fs.list: {\"path\"}）。"};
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

// 原子写的临时文件与目标同目录，保证 rename 不跨文件系统。
// 后缀带进程内自增序号，避免同一路径的并发/重试互相覆盖。
fs::path atomic_temp_path(const fs::path& target) {
    static std::atomic<std::uint64_t> counter{0};
    const std::uint64_t seq = counter.fetch_add(1, std::memory_order_relaxed);
    fs::path temp = target;
    temp += fs::path(".fns-tmp-" + std::to_string(seq));
    return temp;
}

// 写临时文件并落盘（fsync / FlushFileBuffers）；失败时 detail 说明原因。
bool write_temp_synced(const fs::path& temp, std::string_view content, std::string& detail) {
    const std::string temp_utf8 = path_to_utf8(temp);
#if defined(_WIN32)
    HANDLE handle = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        detail = "无法创建临时文件 '" + temp_utf8 + "'：Windows 错误 " +
                 std::to_string(GetLastError()) + "。";
        return false;
    }
    bool ok = true;
    std::size_t offset = 0;
    while (offset < content.size()) {
        const DWORD chunk =
            static_cast<DWORD>(std::min<std::size_t>(content.size() - offset, 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(handle, content.data() + offset, chunk, &written, nullptr) ||
            written == 0) {
            detail = "写入临时文件 '" + temp_utf8 + "' 失败：Windows 错误 " +
                     std::to_string(GetLastError()) + "。";
            ok = false;
            break;
        }
        offset += written;
    }
    if (ok && !FlushFileBuffers(handle)) {
        detail = "刷新临时文件 '" + temp_utf8 + "' 失败：Windows 错误 " +
                 std::to_string(GetLastError()) + "。";
        ok = false;
    }
    CloseHandle(handle);
    return ok;
#else
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        detail = "无法创建临时文件 '" + temp_utf8 + "'：" + std::strerror(errno) + "。";
        return false;
    }
    bool ok = true;
    std::size_t offset = 0;
    while (offset < content.size()) {
        const ssize_t written = ::write(fd, content.data() + offset, content.size() - offset);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            detail = "写入临时文件 '" + temp_utf8 + "' 失败：" + std::strerror(errno) + "。";
            ok = false;
            break;
        }
        offset += static_cast<std::size_t>(written);
    }
    if (ok && ::fsync(fd) != 0) {
        detail = "刷新临时文件 '" + temp_utf8 + "' 失败：" + std::strerror(errno) + "。";
        ok = false;
    }
    if (::close(fd) != 0 && ok) {
        detail = "关闭临时文件 '" + temp_utf8 + "' 失败：" + std::strerror(errno) + "。";
        ok = false;
    }
    return ok;
#endif
}

// 用临时文件原地替换目标；失败时目标保持原样。
bool replace_with_temp(const fs::path& temp, const fs::path& target, std::string& detail) {
#if defined(_WIN32)
    if (!MoveFileExW(temp.c_str(), target.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        detail = "替换 '" + path_to_utf8(target) + "' 失败：Windows 错误 " +
                 std::to_string(GetLastError()) + "。";
        return false;
    }
    return true;
#else
    if (::rename(temp.c_str(), target.c_str()) != 0) {
        detail = "替换 '" + path_to_utf8(target) + "' 失败：" + std::strerror(errno) + "。";
        return false;
    }
    return true;
#endif
}

// 原子写：临时文件落盘后 rename 替换目标。任一步失败都清理临时文件，
// 目标文件保持调用前的字节内容，不会出现"已截断、未写完"的中间态。
CommandResult fs_write_atomic(const FsOptions& options, std::string_view payload) {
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
    fs::create_directories(path->parent_path(), ec);
    if (ec) {
        return std::unexpected(CommandError{
            Status::Failed, "无法创建目录 '" + path_to_utf8(path->parent_path()) +
                                "'：" + ec.message() +
                                "。目标文件未改动。修复：确认父目录可写。"});
    }

    const fs::path temp = atomic_temp_path(*path);
    if (!write_temp_synced(temp, content, detail)) {
        std::error_code cleanup_ec;
        fs::remove(temp, cleanup_ec);
        return std::unexpected(
            CommandError{Status::Failed, detail + "目标文件未改动；临时文件已清理。"});
    }
    if (!replace_with_temp(temp, *path, detail)) {
        std::error_code cleanup_ec;
        fs::remove(temp, cleanup_ec);
        return std::unexpected(CommandError{
            Status::Failed, detail + "目标文件保持原样；临时文件已清理。"
                                     "修复：确认目标不是目录且未被其他进程独占。"});
    }

    return "{\"path\":\"" + json_escape(path_to_utf8(*path)) +
           "\",\"size\":" + std::to_string(content.size()) + "}";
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
        return std::unexpected(CommandError{
            Status::InvalidArgument,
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
        return std::unexpected(
            CommandError{Status::Failed, "无法查询 '" + path_to_utf8(*path) + "' 是否存在：" +
                                             ec.message() +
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

    return "{\"path\":\"" + json_escape(path_to_utf8(*path)) + "\",\"exists\":" +
           (exists ? "true" : "false") + ",\"type\":\"" + type +
           "\",\"size\":" + std::to_string(size) +
           ",\"mtime\":" + std::to_string(mtime) + "}";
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
