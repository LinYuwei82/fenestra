// 滚动文件日志：JSON Lines 输出、按大小轮转与历史文件保留。
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>

#include "fns/kernel/log.h"

namespace {

int g_failures = 0;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << "\n";
        ++g_failures;
    }
}

std::size_t count_lines(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::size_t lines = 0;
    std::string line;
    while (std::getline(in, line)) {
        ++lines;
        if (!line.empty() && line.front() != '{') {
            return 0;
        }
    }
    return lines;
}

}  // namespace

int main() {
    using fns::kernel::install_file_log_sink;
    using fns::kernel::log_info;
    using fns::kernel::set_log_sink;

    std::error_code code;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(code) / "fenestra-log-file-test";
    std::filesystem::remove_all(root, code);
    std::filesystem::create_directories(root, code);
    const std::filesystem::path log_path = root / "app.log";

    check(install_file_log_sink(log_path, 512, 2), "install_file_log_sink failed");
    const std::string padding(40, 'x');
    for (int i = 0; i < 40; ++i) {
        log_info("record " + std::to_string(i), "\"pad\":\"" + padding + "\"");
    }
    set_log_sink({});

    check(std::filesystem::exists(log_path, code), "current log file missing");
    const auto current_lines = count_lines(log_path);
    check(current_lines > 0, "current log file has no valid JSON lines");

    const auto rotated = std::filesystem::path(log_path.string() + ".1");
    check(std::filesystem::exists(rotated, code), "rotated log file missing");
    if (std::filesystem::exists(rotated, code)) {
        check(count_lines(rotated) > 0, "rotated log file has no valid JSON lines");
    }

    // 最多保留 max_files 个历史文件。
    check(!std::filesystem::exists(std::filesystem::path(log_path.string() + ".3"), code),
          "history beyond max_files must be removed");

    std::filesystem::remove_all(root, code);
    if (g_failures == 0) {
        std::cout << "rolling file log verified\n";
    }
    return g_failures == 0 ? 0 : 1;
}
