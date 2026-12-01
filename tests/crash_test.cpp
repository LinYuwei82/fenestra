// 崩溃处理：报告 JSON 格式与处理器安装/恢复的幂等性。
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

#include "fns/kernel/crash.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

}  // namespace

int main() {
    using fns::kernel::CrashReport;
    using fns::kernel::format_crash_report;
    using fns::kernel::install_crash_handler;
    using fns::kernel::uninstall_crash_handler;

    CrashReport report;
    report.app_id = "demo\"app";
    report.code = 3221225477LL;
    report.address = 0x1234;
    report.detail = "boom\nline";
    const std::string json = format_crash_report(report);
    CHECK(json.find("\"app\":\"demo\\\"app\"") != std::string::npos);
    CHECK(json.find("\"code\":3221225477") != std::string::npos);
    CHECK(json.find("\"address\":4660") != std::string::npos);
    CHECK(json.find("\"detail\":\"boom\\nline\"") != std::string::npos);
    CHECK(json.rfind("{\"app\":", 0) == 0);

    // 空应用标识拒绝安装；安装与卸载均幂等。
    CHECK(!install_crash_handler("", {}));
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = std::filesystem::temp_directory_path() /
                     ("fns-crash-" + std::to_string(stamp));
    CHECK(install_crash_handler("crash-test", dir));
    CHECK(install_crash_handler("crash-test", dir));
    uninstall_crash_handler();
    uninstall_crash_handler();

    std::printf("crash_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
