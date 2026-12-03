# Windows 真机验收测试报告

| 项目 | 内容 |
| --- | --- |
| 报告编号 | FNS-ACC-WIN-20261202 |
| 测试日期 | 2026-12-02（Asia/Shanghai） |
| 被测系统 | Fenestra 桌面框架（Win32 + WebView2） |
| 验收构建 | main 分支提交 `568eafc`（报告生成时 main 为 `7f949ed`，仅改 macOS 与测试，不影响本次 Windows 结论） |
| 功能提交 | `3fa6a95` feat(acceptance): Windows 真机验收单实例/崩溃恢复/无障碍/异步 IPC |
| 测试性质 | 真实进程行为验收（非单元测试） |
| 结论 | **通过**，无阻塞缺陷；发现 2 项问题并已修复 |

## 1. 测试目标与范围

本次验收在真实 Windows 进程与真实 WebView2 中验证以下四项框架能力：

1. 单实例：第二个实例转发参数后退出，第一个实例被激活并收到转发参数与深链接。
2. 崩溃恢复：真实崩溃报告落盘，重启后 `last_crash()` 可读回并发布 `crash.recovered`。
3. 无障碍：窗口与 WebView 的可访问名称在 UI Automation 中可见，系统高对比度偏好传入前端。
4. 异步 IPC：`sync_ok` 线程语义、普通 Worker 线程、超时与取消在前端表现为 Promise reject。

不在本次范围：macOS/X11 真机、安装包与签名发布链路、插件宿主进程隔离。

## 2. 测试环境

| 项 | 值 |
| --- | --- |
| 操作系统 | Windows 11 专业版 10.0.26300（x64） |
| CPU | 12th Gen Intel Core i5-12600K |
| WebView2 Runtime | 158.0.4370.45 |
| 编译器/生成器 | Visual Studio 17 2022，MSVC x64 |
| 构建类型 | Release |
| 构建目录 | 独立目录 `build-acceptance`（与插件宿主开发隔离） |
| 测试框架 | CTest + 自定义 PowerShell 驱动脚本 |
| 网络/账号 | 验收不依赖外网；崩溃测试不写入系统级配置 |

### 无交互桌面时跳过 GUI e2e

SSH、服务或无桌面的计划任务会话里 WebView2 无法创建控制器（`0x8007139F`），GUI e2e 必然失败。Windows 上所有 `e2e_*` 测试都经 `e2e_guard` 包裹：检测不到交互桌面（WTS 状态非 Active 或窗口站非 `WinSta0`）时返回 77，CTest 记为 `***Skipped` 并在 `ctest -V` 输出中写明原因，例如：

```text
e2e_guard: SKIP GUI e2e: no interactive desktop (session=0, wts_state=Disconnected, window_station=Service-0x0-...$)
```

- 测试带 `e2e`、`gui` 标签，可用 `ctest -L gui` 只选 GUI e2e，或 `ctest -LE gui` 排除。
- `FNS_E2E_ALLOW_HEADLESS=1`（或 `true`/`yes`）可绕过检测强制执行，仅用于排查。
- 需要真实运行 GUI e2e 时，用登录用户的交互会话执行，例如 `schtasks /Create ... /IT` 后 `schtasks /Run`，并将输出重定向到文件后读回；会话是 RDP 时先 `tscon <id> /dest:console` 送回控制台。

## 3. 测试方法与架构

验收程序 `fenestra_acceptance` 直接链接框架的 `fns_kernel` 与 `fns_platform`，使用真实 Win32 窗口和 WebView2。每个模式将结构化结果写入 JSON Lines 文件，由驱动脚本断言；UI Automation 由独立线程通过 `IUIAutomation` 读取真实 UIA 树。

```text
scripts/acceptance_windows.ps1
  ├─ 模式 primary + launch      → 单实例与深链接
  ├─ 模式 crash + recover       → 崩溃落盘与恢复
  └─ 模式 a11y                  → 页面内部控制 + UIA 探针 + 异步 IPC
```

结果文件（本次运行）：

```text
build-acceptance/acceptance-out/
  single-primary.jsonl
  single-secondary.jsonl
  crash-run.jsonl
  crash-recover.jsonl
  a11y-async.jsonl
  crash-20261202075729985/
    crash-fns-accept-crash-20261202075729985-28996.json
    crash-fns-accept-crash-20261202075729985-28996.dmp
```

## 4. 测试用例与结果

### TC-SI-01 第二个实例转发参数后退出

- 前置：主实例已初始化并进入消息循环。
- 步骤：以同一 `instance_id` 启动第二进程，参数为 `fenestra-accept://open/doc?x=1` 与 `second`。
- 预期：第二进程判定为 Secondary，转发参数后以退出码 0 结束。
- 实测：`state=secondary`，`instance.state=secondary`，退出码 0；日志出现 `instance.forwarded {"args":2}` 与 `instance.not_primary {"state":"secondary"}`。
- 结论：通过。

### TC-SI-02 第一个实例收到转发参数与深链接

- 预期：主实例发布 `instance.forwarded` 与 `deep_link.opened`，载荷完整保留 URL 与额外参数。
- 实测事件：

```json
{"topic":"instance.forwarded","payload":"[\"fenestra-accept://open/doc?x=1\",\"second\"]"}
{"topic":"deep_link.opened","payload":"fenestra-accept://open/doc?x=1"}
```

- 断言：`instance.forwarded`、`deep_link.opened`、`instance.forwarded_contains_url`、`instance.forwarded_contains_extra`、`deep_link.payload` 全部为 `pass:true`。
- 结论：通过。

### TC-SI-03 第一个实例被激活

- 预期：主窗口可见、非最小化，并尝试切换到前台。
- 实测：`instance.window_visible=true`、`instance.window_restored=true`、`instance.foreground=true`。
- 说明：`instance.foreground` 为非必需项，用于兼容受 Windows 前台锁限制的自动化会话；本次实测为 true。
- 结论：通过。

### TC-CR-01 真实崩溃报告落盘

- 步骤：应用初始化完成后，在工作线程制造空指针写入（访问冲突）。
- 预期：进程以非零码退出；生成 JSON 报告与 minidump。
- 实测：退出码 `-1073741819`（`0xC0000005`）；报告内容：

```json
{"app":"fns-accept-crash-20261202075729985","version":"0.1.0","platform":"win32/webview2",
 "window":"Fenestra Acceptance Window","code":3221225477,"detail":"unhandled exception",
 "recent_commands":[]}
```

- 产物：`crash-fns-accept-crash-20261202075729985-28996.json`（430 B）与同名 `.dmp`（117,945 B）。
- 结论：通过。

### TC-CR-02 重启后读回并发布 crash.recovered

- 步骤：使用同一 `crash_app_id` 与崩溃目录重启应用。
- 预期：`last_crash()` 返回记录，初始化期间发布 `crash.recovered`，事件载荷与记录一致。
- 实测：`crash_record.present=true`；报告路径与 app 标识匹配；`crash.recovered.event=true`；`crash.recovered.payload_matches=true`。
- 结论：通过。

### TC-A11Y-01 可访问名称进入 UI Automation

- 配置：窗口名 `Acceptance A11y Window`，WebView 名 `Acceptance A11y WebView`。
- 实测（真实 UIA 树）：
  - `uia.window_name` = `Acceptance A11y Window`
  - `uia.document_name` = `Acceptance A11y WebView`
  - 采样节点：`Acceptance A11y Window | 关闭 | 最大化 | 最小化 | 系统 | Fenestra Acceptance | Fenestra Acceptance - Web 内容 | Acceptance A11y WebView`
- 结论：通过。

### TC-A11Y-02 页面侧可访问名称

- 实测：`name=Acceptance A11y Window`、`role=window`、`ariaLabel=Acceptance A11y WebView`。
- 说明：该断言同时覆盖“导航完成后先写 `aria-label`，再发 `fns:accessibility` 事件”的顺序修复。
- 结论：通过。

### TC-A11Y-03 系统高对比度偏好传入前端

- 实测：系统偏好 `highContrast=false`，页面 `window.__fnsAccessibility.highContrast=false`，`data-fns-high-contrast=false`，三者一致。
- 结论：通过。

### TC-IPC-01 `sync_ok` 内联执行

- 命令：`acc.sync_thread`，`exec_on=Worker`，`sync_ok=true`。
- 实测：IPC/UI 线程 `15924`，处理器返回 `15924`，`async.sync_same_thread=true`。
- 结论：通过。符合“`sync_ok` 跳过线程池、在 IPC/UI 线程内联执行”的框架契约。

### TC-IPC-02 普通 Worker 命令换线程

- 命令：`acc.worker_thread`，`sync_ok=false`。
- 实测：线程池线程 `26528`，与 UI 线程不同，`async.worker_other_thread=true`。
- 结论：通过。

### TC-IPC-03 超时映射为 Promise reject

- 命令：`acc.timeout`，`timeout_ms=100`，处理器耗时 400 ms。
- 实测：前端 reject 为 `TimeoutError:timed_out`，`async.timeout_rejects=true`。
- 结论：通过。

### TC-IPC-04 取消映射为 Promise reject

- 命令：`acc.cancel`，前端使用 `AbortController` 在 80 ms 时取消。
- 实测：前端 reject 为 `AbortError:cancelled`，`async.cancel_rejects=true`。
- 结论：通过。

## 5. 缺陷记录

### BUG-01 无障碍注入顺序竞态（已修复）

| 项 | 内容 |
| --- | --- |
| 严重程度 | 中 |
| 现象 | 导航完成后先发布 `fns:accessibility` 事件，再写入 `aria-label`；订阅者可能读到空名称 |
| 影响 | 页面在事件回调中读取可访问名称会得到空值，UIA 名称可能短暂缺失 |
| 修复 | `Win32WebView` 在 `NavigationCompleted` 中先 `reapply_accessibility()`，再 `notify_navigation()` |
| 回归 | 验收页等待名称落地后读取，断言 `a11y.page_aria_label` 与 UIA 文档名 |

### BUG-02 WebView2 控制器创建失败无日志（已修复）

| 项 | 内容 |
| --- | --- |
| 严重程度 | 低 |
| 现象 | 控制器创建失败时窗口保持空白，只有 `notify_navigation(false)`，无日志信号 |
| 影响 | 崩溃重启、WebView2 运行时异常等场景难以定位 |
| 修复 | 失败分支记录 `webview.controller_failed` 及 HRESULT |
| 回归 | 由真实窗口/页面加载验收覆盖失败路径的可观测性 |

## 6. 风险、已知边界与已知限制

1. **前台激活**：`SetForegroundWindow` 受 Windows 前台锁约束；自动化会话可能返回 false。验收将窗口可见/非最小化列为必需项，前台状态仅作信息记录。
2. **共享 WebView2 用户数据目录**：崩溃进程退出后浏览器进程可能短暂驻留。本次连续多轮验收未再出现页面不加载；如 CI 环境出现该现象，可先确认 `msedgewebview2` 残留进程。
3. **`sync_ok` 语义**：该标记表示“可在 IPC/UI 线程内联执行”，不是“换线程执行”。验收按此契约判定。
4. **UIA 依赖桌面会话**：UI Automation 探针需要可用的桌面窗口站；无桌面会话下该用例不适用。
5. **WebView2 用户数据目录的完整性级别边界（已知边界，不是已知限制）**：Fenestra 的 WebView2 UDF 按用户隔离（默认 `%LOCALAPPDATA%\<app-id>\WebView2`）；同一 Windows 用户在不同完整性级别下启动时，可能因 Windows MIC 的 ACL 规则无法共享同一 UDF。这不是目标场景，框架不会自动修改 UDF 的 ACL；遇到时请确保在同一完整性级别下启动（例如都在普通桌面或都在管理员终端）。该场景下 WebView2 初始化会以 `E_ACCESSDENIED`（`0x80070005`）失败，日志 `webview.environment_failed` / `webview.controller_failed` 的 `detail` 字段会给出完整性级别与 UDF ACL 不兼容的诊断说明。

## 7. 回归与质量闸门

| 检查 | 结果 |
| --- | --- |
| 全量 CTest | 50/50 通过（含 `e2e_acceptance_windows`，耗时 4.24 s；总计 143.14 s） |
| 编译告警 | `/W4 /WX` 通过（验收目标） |
| 单文件行数 | `check_line_limit.py` 通过，全部 ≤ 500 行 |
| 代码格式 | clang-format `--dry-run --Werror` 通过 |
| 双远端 | 功能提交 `3fa6a95` 已推送 Gitee 与 GitHub |

## 8. 结论

本轮 Windows 真机验收的四项能力均按预期工作：单实例转发与深链接载荷完整、崩溃报告与恢复事件闭环、UIA 名称与高对比度偏好可见、异步 IPC 的线程语义与失败语义符合契约。发现的无障碍注入顺序竞态与失败日志缺失均已修复并纳入回归。建议保持 `e2e_acceptance_windows` 在 Windows CI 默认启用。

## 附录 A：复现命令

```powershell
cmake -S . -B build-acceptance -G "Visual Studio 17 2022" -A x64
cmake --build build-acceptance --config Release --target fenestra_acceptance
powershell -File scripts/acceptance_windows.ps1 `
  -Exe build-acceptance/Release/fenestra_acceptance.exe `
  -OutDir build-acceptance/acceptance-out

ctest --test-dir build-acceptance -C Release --output-on-failure
```

关闭验收测试注册：

```powershell
cmake -S . -B build-acceptance -DFENESTRA_ENABLE_ACCEPTANCE_TESTS=OFF
```

## 附录 B：相关文件

- 验收程序：[examples/acceptance/main.cpp](../examples/acceptance/main.cpp)
- 共享支撑：[examples/acceptance/support.cpp](../examples/acceptance/support.cpp)
- UIA 探针：[examples/acceptance/uia_probe_win32.cpp](../examples/acceptance/uia_probe_win32.cpp)
- 驱动脚本：[scripts/acceptance_windows.ps1](../scripts/acceptance_windows.ps1)
