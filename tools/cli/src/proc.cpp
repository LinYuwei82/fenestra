#include "proc.h"

#include <array>
#include <cstdio>

#if defined(_WIN32)
#include <io.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <iostream>

namespace fns::cli {

Captured run_capture(const std::string& command, bool echo) {
    Captured result;
    if (echo) {
        std::cout << "fns: " << command << "\n";
    }
#if defined(_WIN32)
    std::FILE* pipe = _popen(command.c_str(), "r");
#else
    std::FILE* pipe = ::popen(command.c_str(), "r");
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

bool tool_on_path(const std::string& program) {
#if defined(_WIN32)
    const std::string command = "where " + program + " >nul 2>&1";
#else
    const std::string command = "command -v " + program + " >/dev/null 2>&1";
#endif
    return run_capture(command, false).code == 0;
}

}  // namespace fns::cli
