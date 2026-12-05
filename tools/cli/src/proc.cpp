#include "proc.h"

#include <array>
#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
#include <io.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <iostream>

namespace fns::cli {
namespace {

// cmd /c 对「首字符是引号」的命令串会剥掉首尾两个引号，程序名尾巴带残引号＝ERROR_INVALID_NAME，
// 子进程根本不启动（Win 真机判例：sign(manifest)/verify/build/package 全部以引号包程序路径）。
// 整串再包一层引号＝cmd 官方兼容形态；首 token 未加引号的命令保持原样，不动既有绿路径。
std::string spawnable(const std::string& command) {
#if defined(_WIN32)
    if (!command.empty() && command.front() == '"') {
        return "\"" + command + "\"";
    }
#else
    static_cast<void>(command);
#endif
    return command;
}

}  // namespace

Captured run_capture(const std::string& command, bool echo) {
    Captured result;
    if (echo) {
        std::cout << "fns: " << command << "\n";
    }
#if defined(_WIN32)
    std::FILE* pipe = _popen(spawnable(command).c_str(), "r");
#else
    std::FILE* pipe = ::popen(spawnable(command).c_str(), "r");
#endif
    if (pipe == nullptr) {
        result.code = 1;
        result.output = "popen failed";
        return result;
    }
    std::array<char, 4096> buffer{};
    while (std::fgets(buffer.data(), static_cast<int>(buffer.size()), pipe) != nullptr) {
        result.output.append(buffer.data());
    }
#if defined(_WIN32)
    result.code = _pclose(pipe);
#else
    const int status = ::pclose(pipe);
    result.code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
    return result;
}

int run_passthrough(const std::string& command) {
    std::cout << "fns: " << command << "\n";
    const int raw = std::system(spawnable(command).c_str());
#if defined(_WIN32)
    return raw;
#else
    // POSIX system() 返回 wait 状态；对外统一报子进程退出码（与 run_capture 同口径），
    // 否则失败回显会出现 exit 256 这类不可读数字。
    return WIFEXITED(raw) != 0 ? WEXITSTATUS(raw) : 1;
#endif
}

bool tool_on_path(const std::string& program) {
#if defined(_WIN32)
    const std::string command = "where " + program + " >nul 2>&1";
#else
    const std::string command = "command -v " + program + " >/dev/null 2>&1";
#endif
    return run_capture(command, false).code == 0;
}

}  // namespace fns::cli
