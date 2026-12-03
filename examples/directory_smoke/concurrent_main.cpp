// e2e：directory_smoke 并发回归——两个实例同时拉起都必须自检 OK。
// 狗粮复盘：旧样例共用固定临时目录且启动时 remove_all，多实例互删资产
// 导致 404 后 ack 永不到来、进程挂死；修复后每进程唯一临时根，本测试
// 锁定"并发不再互删"这一行为。命令字由 CMake 按平台传入（Windows 走
// e2e_guard，Linux 走 xvfb-run）。
#include <cstdio>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#define FNS_POPEN _popen
#define FNS_PCLOSE _pclose
#else
#include <sys/wait.h>
#define FNS_POPEN popen
#define FNS_PCLOSE pclose
#endif

namespace {

// 逐个加引号拼成命令行：路径可能含空格，按整词传递。
std::string quote_join(const std::vector<std::string>& args) {
    std::string cmd;
    for (const std::string& arg : args) {
        if (!cmd.empty()) {
            cmd += ' ';
        }
        cmd += '"' + arg + '"';
    }
    return cmd;
}

// Windows 的 _popen 经 cmd.exe /c 执行：命令行以引号开头且含多组引号时，
// cmd 会剥掉首尾引号，把 "A" "B" 变成 A" "B（实测报 "The filename,
// directory name, or volume label syntax is incorrect."）。整体再包一层
// 引号后 cmd 还原出原本的两段，退出码与输出才可信。
std::string command_line(const std::vector<std::string>& args) {
    const std::string joined = quote_join(args);
#if defined(_WIN32)
    return '"' + joined + '"';
#else
    return joined;
#endif
}

void read_all(FILE* stream, std::string& out) {
    char buffer[256];
    while (std::fgets(buffer, sizeof(buffer), stream) != nullptr) {
        out += buffer;
    }
}

#if defined(_WIN32)
int exit_code_of(int status) {
    return status;  // _pclose 直接返回退出码
}
#else
int exit_code_of(int status) { return WIFEXITED(status) ? WEXITSTATUS(status) : -1; }
#endif

// 单实例结果：exit 代码（77 = 无桌面跳过）+ 输出是否含 OK 标记。
struct InstanceResult {
    int code = -1;
    bool ok = false;
    bool skip = false;
};

InstanceResult make_result(const std::string& out, int status) {
    InstanceResult result;
    result.code = exit_code_of(status);
    result.ok = out.find("directory_smoke: OK") != std::string::npos;
    result.skip = result.code == 77;
    return result;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: directory_smoke_concurrent <launcher...> <target>\n");
        return 2;
    }
    const std::vector<std::string> args(argv + 1, argv + argc);
    const std::string cmd = command_line(args);

    // 先把两个进程都拉起再等结果，保证生命周期重叠（旧样例的互删窗口）。
    FILE* first = FNS_POPEN(cmd.c_str(), "r");
    FILE* second = FNS_POPEN(cmd.c_str(), "r");
    if (first == nullptr || second == nullptr) {
        std::fprintf(stderr, "directory_smoke_concurrent: spawn failed\n");
        return 2;
    }
    std::string out_first;
    std::string out_second;
    read_all(first, out_first);
    read_all(second, out_second);
    const InstanceResult a = make_result(out_first, FNS_PCLOSE(first));
    const InstanceResult b = make_result(out_second, FNS_PCLOSE(second));

    std::printf("instance A: exit=%d ok=%d\n", a.code, a.ok ? 1 : 0);
    std::printf("instance B: exit=%d ok=%d\n", b.code, b.ok ? 1 : 0);
    if (a.skip || b.skip) {
        return 77;  // 无桌面环境：与 e2e_guard 的跳过约定一致
    }
    if (a.ok && b.ok) {
        std::printf("directory_smoke_concurrent: OK\n");
        return 0;
    }
    std::printf("directory_smoke_concurrent: FAIL\n");
    return 1;
}
