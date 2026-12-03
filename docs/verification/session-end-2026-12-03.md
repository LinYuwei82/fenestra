# 2026-12-03 关窗与会话结束真机验证记录

| 项目 | 内容 |
| --- | --- |
| 验证日期 | 2026-12-03（Asia/Shanghai） |
| 验证范围 | 普通窗口关闭、应用退出拦截（`quit_guard`）、系统会话结束（`app.session_end`） |
| 平台 | macOS（Cocoa / WKWebView）、Windows 11（Win32 / WebView2）、Debian（GTK / WebKitGTK） |
| 证据来源 | Trae 命令执行日志库 `command-execution/*/output.log`、`/tmp/fns-rebase-win-build.log`、`/tmp/fns-rebase-win-tests.log`、`build-ci-macos/Testing/Temporary/LastTest.log`、`build-close-guard/Testing/Temporary/LastTest.log` |
| 摘录副本 | [docs/evidence/session-end-20261203/](../evidence/session-end-20261203/README.md) |
| 结论 | Windows 的 Query 取消/FALSE/CRITICAL、Linux 的 logind/SIGTERM/SessionRemoved 有原始记录；`gtk_query_end`、Windows 确认框视觉呈现、Linux GTK `delete-event` 关窗仍属盲区，不能写成“已验证” |

本记录只写原始日志中能核对到的内容。找不到的记录标“未找到”，不按摘要推断。

## 1. 环境更正：Debian 测试机有 XFCE

此前有“Debian 无图形桌面”的说法，与日志不符。该机 journal 明确出现 `xfce4-session`：

```text
Dec 03 20:09:46 debian dbus-daemon[933]: ... service name='org.xfce.Xfconf' unit='xfconfd.service' requested by ':1.12' (uid=1000 pid=1562 comm="xfce4-session")
Dec 03 20:09:46 debian dbus-daemon[933]: ... Successfully activated service 'org.xfce.Xfconf'
Dec 03 20:09:47 debian systemd[818]: Starting xfce4-notifyd.service - XFCE notifications service...
```

- 该机**有 XFCE 桌面会话**，真实桌面注销在环境上是可测的。
- 但本轮的重启/关机是通过 SSH 下的 `sudo systemctl poweroff` 等系统动作触发，**没有**在 XFCE 图形会话里点击注销。
- 因此“有桌面”成立，“`gtk_query_end` 已被真机验证”仍不成立；后者见盲区第 1 条。
- 20:09:47 的 `xfce4-notifyd: cannot open display` 是 SSH 环境未导出 `DISPLAY` 导致，不是没有桌面。

证据：[linux-xfce-session-journal.log](../evidence/session-end-20261203/linux-xfce-session-journal.log)

## 2. 逐场景验证记录

| 场景 | 平台 | 是否真机 | 时间戳 | 证据摘录 | 原始日志路径 |
| --- | --- | --- | --- | --- | --- |
| cocoa 关窗 / 窗口生命周期（应用窗口 + 关于窗口，`close_window` 与原生 `performClose`，退出/析构） | macOS | 是（真实 Cocoa 子进程，真实 Runtime + runloop） | 2026-12-03 21:25 CST | 5 个场景均 PASS：`close-about-terminate`、`close-about-native-terminate`、`close-main-terminate`、`close-main-native-terminate`、`run-return-reset`；`cocoa_window_lifetime_test: ALL PASS`，耗时 16.84s | `fenestra/build-ci-macos/Testing/Temporary/LastTest.log` L1174–1193 → [摘录](../evidence/session-end-20261203/macos-cocoa-window-lifetime.log) |
| cocoa 退出拦截（空菜单 Cmd+Q、delegate 替换后状态保持） | macOS | 是（真实 `NSApplication`，不进入 runloop） | 2026-12-03 21:25 CST | `cocoa_quit_guard_test: ALL PASS` | 同上 L664–678 → [摘录](../evidence/session-end-20261203/macos-cocoa-quit-guard.log) |
| `quit_guard` 框架流程（脏窗口、取消/确认、保存失败、End/SIGTERM） | macOS | 否（单元测试，`RecordingPlatform`） | 2026-12-03 21:25 CST | `quit_guard_test: ALL PASS`；日志含 `cancelable:false,critical:true`、`proceeding:false`、`quit_guard.save_failed` 等分支 | 同上 L730–778 → [摘录](../evidence/session-end-20261203/macos-quit-guard.log) |
| macOS 全量 CTest | macOS | 是（宿主真实进程） | 2026-12-03 21:24–21:25 CST | `Start testing: Dec 03 21:24` / `End testing: Dec 03 21:25`；64 个 `Test Passed`，0 个 Failed | `fenestra/build-ci-macos/Testing/Temporary/LastTest.log` |
| VS2022 构建（MSVC 14.44 / v17.14.45） | Windows | 是（真实 Windows 主机） | 2026-12-03 20:55–20:58 CST（日志 mtime 20:58:05） | 构建到 `[163/164] Linking session_end_smoke.exe`；无 `error C` / `error LNK`；生成 `win32_close_guard_test.exe`、`quit_guard_test.exe`、`session_end_smoke.exe` | `/tmp/fns-rebase-win-build.log` → [摘录](../evidence/session-end-20261203/windows-vs2022-build.log) |
| `win32_close_guard_test`（真实 `WM_CLOSE` 驱动 Win32Window） | Windows | 是（真实顶层窗口与消息；非交互桌面可跑） | 2026-12-03 20:58 CST（mtime 20:58:12） | `win32_close_guard_test: ALL PASS` | `/tmp/fns-rebase-win-tests.log` → [摘录](../evidence/session-end-20261203/windows-close-guard-and-quit-guard-tests.log) |
| `quit_guard_test`（Windows 分支） | Windows | 否（单元测试，`RecordingPlatform`） | 2026-12-03 20:58 CST | `quit_guard_test: ALL PASS`；日志含 `wm_queryendsession` 的 `cancelable:true` 与 `critical:true` 样本 | 同上 |
| 真实关机：Query 返回 FALSE 后仍收到 `ENDSESSION(TRUE)+CRITICAL` | Windows | 是（真实关机；`system_action shutdown ok=true`；BOOT 显示 19:43 已重启） | 2026-12-03 19:38:53 → 19:38:58 | Query：`cancelable:true,critical:false`，`test_choose=2`，`result=0`（FALSE）；约 5 秒后 `WM_ENDSESSION`：`wparam=1`、`lparam=1073741824`（`ENDSESSION_CRITICAL`）、`critical:true`、`proceeding:true` | `command-execution/09d3c5f7ee249abc79ff80d1902c92bf/output.log` → [摘录](../evidence/session-end-20261203/windows-real-shutdown-critical.log) |
| 真实注销：取消后约 60 秒收到 `ENDSESSION(FALSE)` | Windows | 是（真实注销；`system_action logoff ok=true`） | 19:49:54 → 19:50:54（60s）；20:24:57 → 20:25:58（61s） | Query 返回 `result=0`；随后 `WM_ENDSESSION` 的 `wparam=0`、`lparam=2147483648`（`ENDSESSION_LOGOFF`），payload `proceeding:false` | `command-execution/f8c30956.../output.log`、`29d5a57b.../output.log` → [摘录](../evidence/session-end-20261203/windows-logoff-cancel-endsession-false.log) |
| 双脏窗口重启 | Windows | 是（真实 Windows 主机 + `system_action reboot`；确认按钮为程序化） | 20:26:37 初始化；20:26:43 reboot；20:34:29 两窗口 Query | `window_count=2`；两个 hwnd 各收到一次 `WM_QUERYENDSESSION`（`reason=shutdown`），`test_choose=1`，各自 `result=1`（TRUE） | `command-execution/4e5c9239d7fd718c97acd343fc855c0c/output.log` → [摘录](../evidence/session-end-20261203/windows-dual-dirty-reboot.log) |
| 真实重启（logind） | Debian | 是（真实主机重启；boot 边界 19:15:03 → 19:15:28） | 2026-12-03 19:15:03 | `logind_prepare_for_shutdown`，`save ok=true`；boot -2 结束于 19:15:03、boot -1 开始于 19:15:28 | `command-execution/0523a2f7.../output.log`（转存已消失的 `9ff65beb...`）、`64b830b6.../output.log` → [摘录](../evidence/session-end-20261203/linux-real-reboot.log) |
| 真实关机（logind + SIGTERM 双保存） | Debian | 是（真实主机 `sudo systemctl poweroff`） | 2026-12-03 20:10:17 | 同一秒先 `logind_prepare_for_shutdown`，再 `sigterm`；两次均 `save ok=true`；journal 有 `COMMAND=/usr/bin/systemctl poweroff` | `command-execution/198fb85b.../output.log`、`64b830b6.../output.log` → [摘录](../evidence/session-end-20261203/linux-real-poweroff.log) |
| `SessionRemoved`（进程移出会话 cgroup 后存活） | Debian | 是（真实 logind 事件） | 2026-12-03 20:39:12 | `source=logind_session_removed`，`reason=logoff`，`save ok=true`，`STATE.saved=true`；进程 5560 仍存活 | `command-execution/2d15b2a2.../output.log` → [摘录](../evidence/session-end-20261203/linux-session-removed.log) |
| `linux_session_removed_test` | Debian | 是（Debian 主机构建并运行） | 2026-12-03 20:42:06 | `build_rc=0`；`linux_session_removed_test: ALL PASS` | `command-execution/40a7c004.../output.log` → [摘录](../evidence/session-end-20261203/linux-session-removed-test.log) |
| `gtk_query_end`（XFCE 注销） | Linux | **否（原始记录未找到）** | — | 命令日志库中检索 `gtk_query_end` 仅命中文档自身，没有 `app.session_end` 运行时记录、stdout 或 journal | 未找到 |

## 3. 盲区（不得写成“已支持”）

1. **`gtk_query_end` 只有文档记述，原始记录缺失。**
   在 `command-execution/*/output.log` 中检索 `gtk_query_end`，只命中 `docs/api.md` 的文字；
   没有任何一条 `app.session_end` 的 `source=gtk_query_end` 记录，也没有对应 stdout 或 journal。
   现有证据不能证明框架在真机上收到过该信号。状态：**未验证**。
2. **Windows 确认框只有程序化点击，没有截图或人眼证据。**
   真实关机/注销/双窗口记录里只有 `test_choose`（按钮 1/2）与 `win_message` 返回值；
   没有确认框截图、没有人工点击录像、没有 UIA 读数。只能证明代码会走确认框并按程序选择返回，
   不能证明真实用户看到的文案、按钮本地化与布局。状态：**程序化验证，非视觉验收**。
3. **Linux 本轮未复测 GTK `delete-event` 关窗。**
   本轮 Linux 证据只有 logind / SIGTERM / `SessionRemoved` 与 `linux_session_removed_test`；
   没有 GTK 标题栏关闭、Alt+F4、`delete-event` 或 `window.close_requested` 的运行时记录。
   状态：**未复测**。
4. **Linux 重启轮次的 SIGTERM / 第二次保存记录未找到。**
   19:15:03 的重启存档在 `logind_prepare_for_shutdown` + 一次 `save ok` 后被截断（原文止于 `{"at":"2`），
   `reboot2.jsonl` 原文件已不在磁盘上。只有 20:10:17 的 poweroff 轮次有完整的
   `logind_prepare_for_shutdown` + `SIGTERM` 双保存。状态：**部分缺失**。
5. **Windows 构建日志没有最终汇总行。**
   `/tmp/fns-rebase-win-build.log` 停在 `[163/164]`，没有 `[164/164]`、`Build succeeded` 或
   `0 Error(s)` 汇总。能确认的是三个目标已链接且无编译/链接错误行；不能引用一条显式的构建成功行。
   状态：**记录不完整**。

## 4. 复核方式

- 原始命令日志根目录：
  `/Users/lin/Library/Application Support/Trae CN/ModularData/ai-agent/command-execution/`
- 每条命令的摘录副本在本目录的 [evidence/session-end-20261203](../evidence/session-end-20261203/README.md)，
  文件头含时间戳、原始路径与截断说明。
- macOS 的 `build-ci-macos` 与 `build-close-guard` 是本地构建目录（被 `.gitignore` 的 `build-*/` 忽略），
  退出仓库后不可依赖；所以关键片段已复制进 `docs/evidence/`。
- `build-close-guard/Testing/Temporary/LastTest.log`（2026-12-03 11:33，52 个 Test Passed）
  只含 60 项通用测试，**不含** `cocoa_window_lifetime` / `cocoa_quit_guard`；本轮 macOS 结论以
  `build-ci-macos` 的 21:25 全量结果为准。

## 5. 与 API 文档的关系

[`docs/api.md`](../api.md) 的「真机边界」段落已改为链接本记录，并撤回两条无法用原始日志支撑的表述：

- “实测 XFCE 注销收到 `gtk_query_end`”：改为“仅有文档记述，原始记录未找到”。
- “真实重启和真实 `poweroff` 两次都收到 `SIGTERM` 并保存”：改为“`poweroff` 有完整双保存；
  重启轮次的 `SIGTERM` 记录在现存摘录中缺失”。

其余结论（Windows Query 可取消、`ENDSESSION_CRITICAL` 强制放行、Linux logind/SIGTERM/SessionRemoved
只能落盘不能取消）保持不变。
