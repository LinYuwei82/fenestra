// shell 命令平台执行半段内部接口（非公开头）：shell_commands.cpp 与
// shell_commands_exec_{win32,posix}.cpp 之间的契约。任何平台实现都不得
// 把参数拼进 shell 解释器（§2 D2 注入纪律）。
#pragma once

#include <cstddef>
#include <expected>
#include <string>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/shell_commands.h"

namespace fns::kernel::shell_detail {

struct ShellRunOutcome {
    int exit_code = -1;
    std::string stdout_text;
    std::string stderr_text;
    bool stdout_truncated = false;
    bool stderr_truncated = false;
    bool timed_out = false;
};

// 程序定位（两实现语义一致）：
// resolve_from_path＝false：path 视为文件路径直接执行（UTF-8 入参）；
// resolve_from_path＝true：按 PATH 查找命令名。定位失败：NotFound（detail 给出
// 查找域）。
// run_capture：启动并等待到 deadline；超时＝主动杀（升级 TERM→KILL /
// Win TerminateProcess）并回收，返回时子进程必已死（§2 D4，无孤儿）。
// stdout/stderr 各自读满 max_output_bytes 后继续排空但丢弃（防管道满死锁），
// 溢出置 truncated 旗。
std::expected<ShellRunOutcome, CommandError> run_capture(const ShellProgram& program,
                                                         const std::vector<std::string>& args,
                                                         std::size_t max_output_bytes,
                                                         int timeout_ms);

// spawn_detached：新会话脱离（setsid / CREATE_NEW_PROCESS_GROUP＋DETACHED），
// stdio 丢弃（NUL／/dev/null，§2 D3 MVP），pid 登记进进程内托管表。
std::expected<unsigned long long, CommandError> spawn_detached(
    const ShellProgram& program, const std::vector<std::string>& args);

// kill_managed_pid：只接受托管表内 pid。返回 "killed"（TERM→有界等待→KILL
// 升级）或 "already-exited"（已退出，顺手回收）；表外 pid 返回空串
// （not-managed，无动作即无副作用，调用方序列化为 state 字段）。
std::expected<std::string, CommandError> kill_managed_pid(unsigned long long pid);

// 当前可执行文件所在目录（UTF-8，无尾分隔符）；$APPDIR 展开用。
std::string app_dir_utf8();

}  // namespace fns::kernel::shell_detail
