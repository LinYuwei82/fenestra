# 2026-12-03 会话结束真机验证 · 证据索引

本目录保存 [2026-12-03 验证记录](../../verification/session-end-2026-12-03.md) 引用的原始输出片段。
每条命令一个文件，文件头标注时间戳、原始日志路径与摘录范围。

## 证据文件

| 文件 | 场景 | 时间戳（Asia/Shanghai） | 原始日志 |
| --- | --- | --- | --- |
| `macos-cocoa-window-lifetime.log` | macOS cocoa 关窗 / 窗口生命周期 | 2026-12-03 21:25 | `fenestra/build-ci-macos/Testing/Temporary/LastTest.log` |
| `macos-cocoa-quit-guard.log` | macOS cocoa quit_guard | 2026-12-03 21:25 | 同上 |
| `macos-quit-guard.log` | macOS quit_guard（保存失败 / End 路径） | 2026-12-03 21:25 | 同上 |
| `windows-vs2022-build.log` | Windows VS2022 构建 | 2026-12-03 20:55–20:58 | `/tmp/fns-rebase-win-build.log` |
| `windows-close-guard-and-quit-guard-tests.log` | Windows `win32_close_guard_test` / `quit_guard_test` | 2026-12-03 20:58 | `/tmp/fns-rebase-win-tests.log` |
| `windows-real-shutdown-critical.log` | Windows 真实关机 + `ENDSESSION(TRUE)+CRITICAL` | 2026-12-03 19:38:53 → 19:38:58 | `command-execution/09d3c5f7.../output.log` |
| `windows-logoff-cancel-endsession-false.log` | Windows 真实注销取消后 60 秒收 `ENDSESSION(FALSE)` | 2026-12-03 19:49:54 → 19:50:54；20:24:57 → 20:25:58 | `command-execution/f8c30956...`、`29d5a57b...` |
| `windows-dual-dirty-reboot.log` | Windows 双脏窗口重启 | 2026-12-03 20:26:37 / 20:26:43 / 20:34:29 | `command-execution/4e5c9239...` |
| `linux-real-reboot.log` | Linux 真实重启（logind） | 2026-12-03 19:15:03 → 19:15:28 | `command-execution/0523a2f7...`、`64b830b6...` |
| `linux-real-poweroff.log` | Linux 真实关机（logind + SIGTERM 双保存） | 2026-12-03 20:10:17 | `command-execution/198fb85b...`、`64b830b6...` |
| `linux-session-removed.log` | Linux `SessionRemoved`（进程移出 cgroup 后存活） | 2026-12-03 20:39:12 | `command-execution/2d15b2a2...` |
| `linux-session-removed-test.log` | Linux `linux_session_removed_test` | 2026-12-03 20:42:06 | `command-execution/40a7c004...` |
| `linux-xfce-session-journal.log` | Debian 测试机存在 XFCE 会话 | 2026-12-03 20:09:46 | `command-execution/198fb85b...` |

命令执行日志根目录：

```text
/Users/lin/Library/Application Support/Trae CN/ModularData/ai-agent/command-execution/
```

## 复核方式

- 原始日志可能被后续运行滚掉；本目录的摘录用于长期复核。
- 摘录保留原始 JSONL / stdout 行，不做改写；文件头注明是否截断。
- 找不到的原始记录不补写，统一记入验证记录的「盲区」。
