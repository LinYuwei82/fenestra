#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace fns::kernel {

// 日志级别：数值越大越严重。
enum class LogLevel {
    Trace = 0,
    Debug = 1,
    Info = 2,
    Warn = 3,
    Error = 4,
};

// 一条结构化日志；fields 为合法 JSON 对象片段（可空），如 "\"window\":1"。
struct LogRecord {
    LogLevel level{};
    std::string message;
    std::string fields;
};

using LogSink = std::function<void(const LogRecord&)>;

std::string_view log_level_name(LogLevel level) noexcept;

// 解析级别名（trace/debug/info/warn/error，大小写不敏感）；失败返回 false。
bool parse_log_level(std::string_view text, LogLevel& out) noexcept;

// 安装自定义出口；传空回调恢复默认（stderr JSON Lines）。
void set_log_sink(LogSink sink);

// 渲染为一行 JSON（带换行）；文件出口与 stderr 出口共用同一格式。
std::string format_log_record(const LogRecord& record);

// 安装滚动文件出口（JSON Lines）：写入超过 max_bytes 时轮转，
// 历史文件保留为 <path>.1 ... <path>.<max_files>。返回 false 表示文件无法打开。
bool install_file_log_sink(const std::filesystem::path& path,
                           std::size_t max_bytes = 4u * 1024u * 1024u, std::size_t max_files = 3);

// 设置最小输出级别；默认 Info，环境变量 FNS_LOG_LEVEL 可覆盖初始值。
void set_log_level(LogLevel level) noexcept;
LogLevel log_level() noexcept;

// 写一条日志；低于当前级别时丢弃。
void log_message(LogLevel level, std::string_view message, std::string_view fields = {});

inline void log_info(std::string_view message, std::string_view fields = {}) {
    log_message(LogLevel::Info, message, fields);
}

inline void log_warn(std::string_view message, std::string_view fields = {}) {
    log_message(LogLevel::Warn, message, fields);
}

inline void log_error(std::string_view message, std::string_view fields = {}) {
    log_message(LogLevel::Error, message, fields);
}

// 转义为 JSON 字符串内容（不含首尾引号）。
std::string json_escape(std::string_view text);

}  // namespace fns::kernel
