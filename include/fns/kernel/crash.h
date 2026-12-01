#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace fns::kernel {

// 崩溃报告：触发信号/异常码、地址、应用标识与附加说明。
struct CrashReport {
    std::string app_id;
    long long code = 0;
    unsigned long long address = 0;
    std::string detail;
};

// 渲染为单行 JSON，便于日志与上报管道消费。
std::string format_crash_report(const CrashReport& report);

// 安装全局崩溃处理器：捕获未处理 C++ 异常与致命信号，
// 把报告写入 dump_dir（crash-<app_id>-<pid>.json）；dump_dir 为空时只写 stderr。
// 返回 false 表示平台不支持或安装失败。
bool install_crash_handler(std::string_view app_id, const std::filesystem::path& dump_dir);

// 恢复默认处理；主要供测试与嵌入式场景使用。
void uninstall_crash_handler();

}  // namespace fns::kernel
