#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "fns/kernel/command.h"

namespace fns::kernel {

// 受控外部进程命令集（#9，docs/shell-http-commands.md §2 D1–D4）：
// shell.execute / shell.spawn / shell.kill，capability 与命令同名，默认拒绝
// （网关按 CapabilityPolicy 校验）。白名单为空时调用方不注册＝命令不存在＝
// 网关 NotFound（默认拒绝且零破坏）。
//
// 注入纪律：参数按数组传递，任何平台都不拼 shell 命令行字符串——Windows
// CreateProcessW＋MSVCRT 转义（#25 判例），POSIX fork＋execv。程序本体只允许
// 白名单条目（name 定位），path 为绝对路径、$APPDIR 前缀（应用目录锚定，
// sidecar）或裸命令名（仅 resolve="path" 条目允许 PATH 查找）。
//
// payload/result 均为 JSON：
//   shell.execute {"program","args"[, "timeout_ms"]}
//                 → {"program","exit_code","stdout","stderr",
//                    "stdout_truncated","stderr_truncated","timed_out"}
//                 超时＝先杀后回（返回时无存活子进程，§2 D4）。
//   shell.spawn   {"program","args"} → {"program","pid"}
//                 detached 新会话；stdout/stderr 丢弃（MVP 边界，§2 D3）。
//   shell.kill    {"pid"} → {"pid","state"}
//                 state: killed（SIGTERM→有界等待→SIGKILL 升级）/ already-exited
//                 （已回收，返回码不可得）/ not-managed（非本进程 spawn 登记）。
// 白名单外 program / 模板不匹配 args ＝ Forbidden，detail 点名
// Fenestra.toml [[shell.allowed]]（三要素纪律，照抄 fs 边界报错口径）。
struct ShellProgram {
    std::string name;                // IPC 调用键（payload.program）
    std::string path;                // 注册期不校验存在性；执行期解析（$APPDIR 占位已在注册期展开）
    bool resolve_from_path = false;  // true＝允许 PATH 查找
    std::vector<std::string> arg_template;  // 字面段＋"{n}" 占位段（§2 D2）
};

struct ShellOptions {
    std::vector<ShellProgram> programs;
    // stdout/stderr 各自捕获上限；超限截断并置 *_truncated。
    std::size_t max_output_bytes = 256 * 1024;
    int default_timeout_ms = 30000;
    // payload.timeout_ms 的钳位上限（§2 D1 的 10 min）。
    int max_timeout_ms = 600000;
};

// 依次注册 shell.execute / shell.spawn / shell.kill；返回注册成功的数量
// （同名已存在时该条跳过，照 fs 先例）。programs 为空也照常注册——
// 空表＝一切 program 均 Forbidden（fail-closed，与 fs 空 roots 同纪律）；
// 「不注册」由调用方（Runtime 按配置声明）决定。
int register_shell_commands(CommandRegistry& registry, const ShellOptions& options);

// 参数模板匹配纯函数（表驱动单测，不依赖平台代码）：
// 段数必须相等；无 "{" 开头的段逐字相等；"{n}" 段接受任意单个 token。
bool match_arg_template(const std::vector<std::string>& pattern,
                        const std::vector<std::string>& args);

}  // namespace fns::kernel
