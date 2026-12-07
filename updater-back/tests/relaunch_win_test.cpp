// §13.1 Windows relaunch 真实现验证（三进程结构）：supervisor _spawnv(parent) →
// parent relaunch(exe, argv) 自身 ExitProcess(0) → 新映像 child 落 argv 快照。
// S1 不让位 relaunch：只断言成功不返回、父退出码 0、child 落盘与 argv 往返；
//    child 角色取决于「父终止 vs 子竞取」时序（正是 §13.1 要求先让位的根因），不断言。
// S2 让位后 relaunch：互斥体已 release，child 确定性竞取 Primary + 同 argv 往返。
// S3 存活 holder（不经 relaunch）：holder 持锁期间新进程确定性撞 Secondary——
//    「撞存活互斥体→误判」机制本身走确定性验证。
// POSIX 侧同语义由 apply_test::test_relaunch_argv（fork+execv）覆盖。
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <process.h>
#include <windows.h>

#include "fns/kernel/platform.h"
#include "fns/kernel/single_instance.h"
#include "fns/updater_back/apply.h"

namespace {

namespace fs = std::filesystem;
using fns::kernel::InstanceCommandLine;
using fns::kernel::InstanceState;
using fns::kernel::SingleInstance;

int g_failures = 0;
int g_argc = 0;
char** g_argv = nullptr;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

fs::path temp_file(std::string_view tag) {
    return fs::temp_directory_path() / ("fns_relaunch_win_" + std::string(tag));
}

std::vector<std::string> split_nul(std::string_view raw) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\0') {
            out.emplace_back(raw.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

// relaunch 往返的业务参数（空格/UTF-8/等号）。仅经 relaunch（宽字符链路）传入时
// 断言全量；_spawnv 走 ANSI 码页，中文在 holder 场景只作占位不比对。
constexpr const char* kArgSpace = "has space";
constexpr const char* kArgUtf8 = "\xe4\xb8\xad\xe6\x96\x87-\xe5\x90\x8d.md";  // 中文-名.md
constexpr const char* kArgFlag = "--flag=1";

// child 模式：args = [exe, --child, <id>, <报告文件>, 业务参数...]；写 NUL 分隔
// [角色, argv0, 业务参数...]。UTF-8 参数须来自 platform_command_line_args（#25）。
int run_child(const std::vector<std::string>& args, const std::string& self) {
    if (args.size() < 5) {
        return 2;
    }
    SingleInstance si(args[2]);
    const InstanceState state = si.acquire();
    si.release();
    std::string body;
    body += (state == InstanceState::Primary ? "primary" : "secondary");
    body.push_back('\0');
    body += self;
    body.push_back('\0');
    for (std::size_t i = 4; i < args.size(); ++i) {
        body += args[i];
        body.push_back('\0');
    }
    std::ofstream out(fs::path(args[3]), std::ios::binary | std::ios::trunc);
    out << body;
    return 0;
}

// holder 模式：args = [exe, --hold, <id>, <标记文件>]；竞取 Primary 后置标记、
// 持锁 3s 再让位退出。supervisor 以标记文件确认「锁已存活」。
int run_holder(const std::vector<std::string>& args) {
    if (args.size() < 4) {
        return 2;
    }
    SingleInstance si(args[2]);
    if (si.acquire() != InstanceState::Primary) {
        return 41;
    }
    {
        std::ofstream marker(fs::path(args[3]), std::ios::binary | std::ios::trunc);
        marker << "1";
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(3000));
    si.release();
    return 0;
}

// parent 模式：args = [exe, --parent, <id>, <报告文件>, <hold|yield>]。可选让位后
// relaunch 回自身 child 模式；relaunch 成功不得返回，返回即失败（exit 42）。
int run_parent(const std::vector<std::string>& args, const std::string& self) {
    if (args.size() < 5) {
        return 2;
    }
    SingleInstance si(args[2]);
    if (si.acquire() != InstanceState::Primary) {
        return 41;
    }
    if (std::string_view(args[4]) == "yield") {
        si.release();
    }
    const InstanceCommandLine payload = {"--child", args[2],  args[3],
                                         kArgSpace, kArgUtf8, kArgFlag};
    fns::updater_back::relaunch(fs::path(self), payload);
    return 42;
}

HANDLE spawn(const std::string& self, const std::vector<std::string>& args) {
    std::vector<const char*> argv;
    argv.reserve(args.size() + 2);
    argv.push_back(self.c_str());
    for (const std::string& arg : args) {
        argv.push_back(arg.c_str());
    }
    argv.push_back(nullptr);
    const intptr_t handle = _spawnv(_P_NOWAIT, self.c_str(), argv.data());
    return handle == -1 ? nullptr : reinterpret_cast<HANDLE>(handle);
}

bool wait_exit(HANDLE process, DWORD timeout_ms, DWORD& code) {
    const DWORD waited = ::WaitForSingleObject(process, timeout_ms);
    code = 0xFFFFFFFF;
    if (waited == WAIT_OBJECT_0) {
        ::GetExitCodeProcess(process, &code);
    }
    ::CloseHandle(process);
    return waited == WAIT_OBJECT_0;
}

// 新映像落盘异步，最多等 timeout×50ms。
bool wait_file(const fs::path& path) {
    std::error_code ec;
    for (int i = 0; i < 200; ++i) {
        if (fs::exists(path, ec)) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

std::vector<std::string> read_report(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    const std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return split_nul(raw);
}

// S1/S2：supervisor → parent --relaunch→ child。assert_primary=让位场景才比对角色。
void run_relaunch_case(std::string_view tag, bool yield, bool assert_primary) {
    const std::string id = std::string("fns-relaunch-") + std::string(tag);
    const fs::path report = temp_file(std::string(tag) + ".child");
    const std::string self = fns::kernel::platform_command_line_args(g_argc, g_argv)[0];
    std::error_code ec;
    fs::remove(report, ec);

    HANDLE parent = spawn(self, {"--parent", id, report.string(), yield ? "yield" : "hold"});
    CHECK(parent != nullptr);
    if (!parent) {
        return;
    }
    // parent 必须被 relaunch 的 ExitProcess 终止（成功不返回），退出码 0。
    DWORD exit_code = 0xFFFFFFFF;
    CHECK(wait_exit(parent, 15000, exit_code));
    CHECK(exit_code == 0);  // 42=relaunch 返回；41=未抢到 Primary。

    CHECK(wait_file(report));
    const std::vector<std::string> got = read_report(report);
    CHECK(got.size() == 5);
    if (got.size() == 5) {
        if (assert_primary) {
            CHECK(got[0] == "primary");
        }
        CHECK(got[1] == self);
        CHECK(got[2] == kArgSpace);
        CHECK(got[3] == kArgUtf8);
        CHECK(got[4] == kArgFlag);
    }
    fs::remove(report, ec);
}

// S3：holder 持锁存活期间启动 child → 确定性 Secondary（误判机制实证，不经 relaunch）。
void run_holder_case() {
    const std::string id = "fns-relaunch-holder";
    const fs::path marker = temp_file("holder.mark");
    const fs::path report = temp_file("holder.child");
    const std::string self = fns::kernel::platform_command_line_args(g_argc, g_argv)[0];
    std::error_code ec;
    fs::remove(marker, ec);
    fs::remove(report, ec);

    HANDLE holder = spawn(self, {"--hold", id, marker.string()});
    CHECK(holder != nullptr);
    if (!holder) {
        return;
    }
    CHECK(wait_file(marker));  // 锁已建立，holder 还剩 ~3s 持锁窗口。

    // _spawnv 不引号包裹含空格参数，holder 场景只验角色不验引号往返，用简单参数。
    HANDLE child = spawn(self, {"--child", id, report.string(), "a", "b", "c"});
    CHECK(child != nullptr);
    DWORD child_code = 0xFFFFFFFF;
    CHECK(child != nullptr && wait_exit(child, 15000, child_code));
    CHECK(child_code == 0);

    CHECK(wait_file(report));
    const std::vector<std::string> got = read_report(report);
    CHECK(got.size() == 5);
    if (!got.empty()) {
        CHECK(got[0] == "secondary");  // 撞存活互斥体 = §13.1 让位前提的实证。
    }
    DWORD holder_code = 0xFFFFFFFF;
    CHECK(wait_exit(holder, 15000, holder_code));
    CHECK(holder_code == 0);
    fs::remove(marker, ec);
    fs::remove(report, ec);
}

}  // namespace

int main(int argc, char** argv) {
    g_argc = argc;
    g_argv = argv;
    // 宽字符命令行解码（#25）：三种子模式都以此为参数事实源，不用 ANSI 窄 argv。
    const std::vector<std::string> args = fns::kernel::platform_command_line_args(argc, argv);
    const std::string self = args.empty() ? std::string(argv[0]) : args[0];
    if (args.size() >= 5 && args[1] == "--child") {
        return run_child(args, self);
    }
    if (args.size() >= 4 && args[1] == "--hold") {
        return run_holder(args);
    }
    if (args.size() >= 5 && args[1] == "--parent") {
        return run_parent(args, self);
    }

    // S1：不让位 relaunch（角色随时序漂移，只验不返回/argv/落盘）。
    run_relaunch_case("hold", /*yield=*/false, /*assert_primary=*/false);
    // S2：先 release 再 relaunch——让位交接后 child 确定性 Primary。
    run_relaunch_case("yield", /*yield=*/true, /*assert_primary=*/true);
    // S3：存活 holder——误判 Secondary 机制的确定性实证。
    run_holder_case();

    std::printf("relaunch_win_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
