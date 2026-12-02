# Windows 真机验收记录

本记录对应框架能力在真实 Windows 进程中的验收，不是单元测试结果。

## 验收环境

- 系统：Windows 11 专业版 10.0.26300（x64）
- CPU：12th Gen Intel Core i5-12600K
- WebView2 Runtime：158.0.4370.45
- 构建：Visual Studio 17 2022，Release，独立构建目录（未与插件宿主开发共用）
- 验收程序：[examples/acceptance/main.cpp](../examples/acceptance/main.cpp)
- 驱动脚本：[scripts/acceptance_windows.ps1](../scripts/acceptance_windows.ps1)

## 复现方式

```powershell
cmake -S . -B build-acc -G "Visual Studio 17 2022" -A x64
cmake --build build-acc --config Release --target fenestra_acceptance
powershell -File scripts/acceptance_windows.ps1 `
  -Exe build-acc/Release/fenestra_acceptance.exe
```

默认构建会在 Windows 上注册 `e2e_acceptance_windows` 测试；如需关闭：

```powershell
cmake -S . -B build-acc -DFENESTRA_ENABLE_ACCEPTANCE_TESTS=OFF
```

## 无交互桌面时跳过 GUI e2e

SSH、服务或无桌面的计划任务会话里 WebView2 无法创建控制器（`0x8007139F`），GUI e2e 必然失败。
Windows 上所有 `e2e_*` 测试都经 `e2e_guard` 包裹：检测不到交互桌面（WTS 状态非 Active 或窗口站非 `WinSta0`）时返回 77，
CTest 记为 `***Skipped` 并在 `ctest -V` 输出中写明原因，例如：

```text
e2e_guard: SKIP GUI e2e: no interactive desktop (session=0, wts_state=Disconnected, window_station=Service-0x0-...$)
```

- 测试带 `e2e`、`gui` 标签，可用 `ctest -L gui` 只选 GUI e2e，或 `ctest -LE gui` 排除。
- `FNS_E2E_ALLOW_HEADLESS=1`（或 `true`/`yes`）可绕过检测强制执行，仅用于排查。
- 需要真实运行 GUI e2e 时，用登录用户的交互会话执行，例如 `schtasks /Create ... /IT` 后 `schtasks /Run`，
  并将输出重定向到文件后读回；会话是 RDP 时先 `tscon <id> /dest:console` 送回控制台。

## 验收结果

| 能力 | 验证方式 | 结果 |
| --- | --- | --- |
| 单实例与深链接 | 启动主实例后启动第二个进程；第二个进程转发参数并以 0 退出，主实例收到 `instance.forwarded` 与 `deep_link.opened`，窗口可见且已从最小化恢复 | 通过 |
| 崩溃恢复 | 主线程制造真实访问冲突；JSON 报告与 minidump 落盘；重启后 `last_crash()` 读回同一记录并发布 `crash.recovered` | 通过 |
| 无障碍 | 页面可访问名称、`data-fns-high-contrast` 与系统偏好一致；UI Automation 读取到窗口名与 WebView 文档名 | 通过 |
| 异步 IPC | `sync_ok` 命令在 IPC/UI 线程内联执行（28876）；普通 Worker 命令在线程池执行（29196）；100ms 超时映射为 `TimeoutError:timed_out`；`AbortController` 取消映射为 `AbortError:cancelled` | 通过 |

关键证据：

- 单实例转发 payload：`["fenestra-accept://open/doc?x=1","second"]`
- 崩溃报告：`"code":3221225477`、`"detail":"unhandled exception"`，同时生成 `.dmp`
- UIA 窗口名：`Acceptance A11y Window`
- UIA 文档名：`Acceptance A11y WebView`（与页面 `aria-label` 一致）
- 系统高对比度：`false`，页面注入值同为 `false`

## 发现与修复

1. 无障碍注入顺序竞态
   - 现象：`fns:accessibility` 事件先于 `aria-label` 写入触发，订阅者可能读到空名称。
   - 修复：`Win32WebView` 在导航完成后先执行 `reapply_accessibility()`，再 `notify_navigation()`。
   - 回归：验收页等待 `aria-label` 落地后读取，脚本断言 `a11y.page_aria_label` 与 UIA 文档名。

2. WebView2 控制器创建失败无日志
   - 现象：崩溃重启等场景下控制器创建失败时窗口保持空白，排障无信号。
   - 修复：失败分支记录 `webview.controller_failed` 及 HRESULT。

3. 前台激活的判定口径
   - `focus_window` 已执行 `ShowWindow`/`SetForegroundWindow`；自动化会话受 Windows 前台锁限制。
   - 验收断言窗口可见且非最小化，实际前台状态作为非必需信息记录。

4. `sync_ok` 线程语义
   - `sync_ok` 的契约是在 IPC/UI 线程内联执行、跳过线程池；验收按此契约验证，而非要求其换线程。

## 回归状态

- `ctest --test-dir build-acc -C Release`：50/50 通过（包含 `e2e_acceptance_windows`）。
- `python scripts/check_line_limit.py`：全部第一方源文件不超过 500 行。
