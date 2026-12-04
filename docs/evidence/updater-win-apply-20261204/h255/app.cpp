// WP4 被测 app（仅真机轮物料，不入正式库）：无 GUI 控制台程序。
// --report <out>：relaunch 信标——写入自身路径/pid/argv，证明重启进程为新安装文件。
// --resident <pidfile> <sec>：模拟在场运行的旧版应用（锁自身文件，验证原位覆盖）。
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

std::wstring self_path() {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return path;
}

// 宽参转 UTF-8（信标文件用 ASCII 安全转义不便，直接记长度与简化串）。
std::string narrow(const std::wstring& w) {
    std::string out;
    for (wchar_t c : w) {
        out += (c < 0x20 || c > 0x7e) ? '?' : static_cast<char>(c);
    }
    return out;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    std::vector<std::wstring> args(argv + 1, argv + argc);
    if (args.size() >= 1 && args[0] == L"--report" && argc >= 3) {
        FILE* f = _wfopen(args[1].c_str(), L"w");
        if (!f) {
            return 2;
        }
        std::fprintf(f, "{\"event\":\"relaunch_beacon\",\"exe_path\":\"%s\",\"pid\":%lu",
                     narrow(self_path()).c_str(), GetCurrentProcessId());
        for (size_t i = 1; i < args.size(); ++i) {
            std::fprintf(f, ",\"arg%zu\":\"%s\"", i, narrow(args[i]).c_str());
        }
        std::fprintf(f, "}\n");
        std::fflush(f);
        std::fclose(f);
        return 0;
    }
    if (args.size() >= 3 && args[0] == L"--resident") {
        FILE* f = _wfopen(args[1].c_str(), L"w");
        if (f) {
            std::fprintf(f, "{\"event\":\"resident_old\",\"exe_path\":\"%s\",\"pid\":%lu}\n",
                         narrow(self_path()).c_str(), GetCurrentProcessId());
            std::fflush(f);
            std::fclose(f);
        }
        Sleep(static_cast<DWORD>(std::wcstol(args[2].c_str(), nullptr, 10)) * 1000u);
        return 0;
    }
    std::fwprintf(stderr, L"usage: app --report <out> | --resident <pidfile> <sec>\n");
    return 1;
}
#else
int main() { return 0; }
#endif
