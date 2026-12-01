#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

// 崩溃报告：触发信号/异常码、地址、应用标识、运行环境与附加说明。
// 版本、平台、当前窗口、最近 IPC 命令与堆栈由运行时上下文填充，均可能为空。
struct CrashReport {
    std::string app_id;
    std::string app_version;
    std::string platform;
    std::string window;
    long long timestamp = 0;
    long long code = 0;
    unsigned long long address = 0;
    std::string detail;
    std::string stack;
    std::vector<std::string> recent_commands;
};

// 渲染为单行 JSON，便于日志与上报管道消费。
std::string format_crash_report(const CrashReport& report);

// 设置崩溃报告附带的运行环境；安装处理器后由框架在启动时调用。
// 参数复制到定长缓冲，信号处理器可安全读取。
void set_crash_context(std::string_view app_version, std::string_view platform,
                       std::string_view window);

// 更新“当前窗口”标题，供多窗口焦点切换时调用。
void set_crash_window(std::string_view window);

// 记录最近执行的一条 IPC 命令（保留最近 16 条，超长名称截断）。
// 可在任意线程调用；信号处理器读取时不加锁。
void record_recent_command(std::string_view command_name);

// 清空最近命令环；主要供测试与嵌入式场景使用。
void clear_recent_commands();

// 安装全局崩溃处理器：捕获未处理 C++ 异常与致命信号，
// 把报告写入 dump_dir（crash-<app_id>-<pid>.json）；dump_dir 为空时只写 stderr。
// 返回 false 表示平台不支持或安装失败。
bool install_crash_handler(std::string_view app_id, const std::filesystem::path& dump_dir);

// 恢复默认处理；主要供测试与嵌入式场景使用。
void uninstall_crash_handler();

// 重启后读取上次崩溃：返回 dump_dir 中最新写入的 crash-<app_id>-*.json。
// app_id 为空时匹配全部 crash-*.json；目录不存在或无匹配时返回 nullopt。
struct CrashRecord {
    std::filesystem::path path;
    std::string json;
};

std::optional<CrashRecord> read_last_crash(const std::filesystem::path& dump_dir,
                                           std::string_view app_id = {});

}  // namespace fns::kernel
