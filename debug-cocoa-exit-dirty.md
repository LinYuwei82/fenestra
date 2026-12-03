# Debug: cocoa-exit-dirty

- Status: [FIXED-ACCEPTED-macOS]（2026-12-03 修复落地于 `macmini/fix-cocoa-window-exit-lifetime`；真机验收见 `docs/evidence/accept-cocoa-slot-20261203/ACCEPTANCE.md`：exit_repro 8 场景×10 轮、MoteFenestra about 循环/复用/有脏态各 5 轮、有脏主窗 AX 5 场景 25 有效轮，全部 exit 0 且按 PID/名匹配无新 `.ips`；修复前对照同流程稳定 SIGSEGV。Windows/GTK 未接线，不扩展结论）
- progress_status: fix-accepted-macos
- 修复（2026-12-03）：窗口真实关闭经 `set_closed_handler` 恰回调一次，Runtime 同步置槽位墓碑并失效
  `about_window_index_`，拆除（面板→IPC→WebView→窗口）投递主线程延后执行；`show_about_window`
  复用已开关于窗，不再堆积槽位。回归见 `tests/cocoa_window_lifetime_test.mm` 新增
  `*-slot-detach` / `close-main-native-suspend` / `about-reuse` 场景（本机全绿）。
  窗口/桥/生命周期语义见 `docs/api.md`「窗口槽位生命周期」。
  边界（2026-12-03 后续对齐）：Windows（`WM_DESTROY`）/ Linux/GTK（`destroy`）已接关闭通知——
  Windows 真机 `win32_close_guard` closed 场景 + 全量 ctest 67/67 + 交互桌面 e2e 11/11；
  Linux `gtk_window_lifetime`（xvfb）+ 全量 ctest 64/64。两平台未做 macOS 级真机多轮验收，
  验证层级见 `docs/api.md`「窗口槽位生命周期」。
- Issue: 核对真实 MoteFenestra 有脏文档退出/关窗，以及 CocoaWindow 所有权和销毁顺序。
- Project root: `/Users/lin/Projects/fenestra`（框架所有权）与 `/Users/lin/Projects/mote`（应用分支）。
- Evidence Source: existing local structured log path + macOS `.ips` + 自动化动作结果。
- Evidence Directory: `/tmp/fenestra-dirty-evidence`
- Baseline: Mote `e0bf9921e2a7a474d31afc8141fce95ded756fbd`；测试 .app 来自隔离 `build/head-repro`，不包含 Mote 工作区未提交的 Sparkle 改动；构建时 Fenestra 为 `379e7c1`，被测可执行 SHA256 `e39d4d15fa0f5e4afbd2529f6d44db275444b69c9ddd8346ba62621508b00d57`。
- 并行记录: `debug-cocoa-exit-segv.md` 已证明关于窗 `releasedWhenClosed` 悬空路径；本记录只补有脏主窗口和所有权，不修改其文件或业务代码。

## Hypotheses & Verification

| ID | Hypothesis | Observation point | Status |
|----|------------|-------------------|--------|
| D1 | 有脏 Cmd+Q 确认后的 force 重入与 Runtime 窗口析构导致崩溃 | dirty=1、退出对话框、第二次 terminate、退出码/ips | REJECTED as necessary cause for main-window path: 10 轮直接确认 + 11 轮取消后确认均 exit 0；关于窗另有独立触发条件 |
| D2 | 有脏关窗的保存/不保存/取消分支存在异步回调或 delegate 重入风险 | dirty=1、MOTE_ANSWER 分支、保存完成/窗口关闭/进程退出 | REJECTED for tested branches: discard 10、save 10、cancel 11 均正常；保存文件均 11 字节 |
| D3 | Mote 主窗口因 `releasedWhenClosed=NO` 与 shell delegate 保活，生命周期不同于关于窗 | 所有权代码、窗口关闭后的槽位和 dealloc 顺序 | CONFIRMED: 主窗口显式 NO；关于窗默认 YES；两者都有 Runtime 槽位滞后 |
| D4 | 旧“并行中间态”说法不成立；至少关于窗路径在当前 HEAD 可稳定复现 | 同 UUID 二进制的真实 Mote 关于窗 5/5 SIGSEGV，以及 `releasedWhenClosed=NO` 对照 | CONFIRMED: “只是并行中间态、当前 HEAD 不可复现”不成立 |

## Ownership / destruction order (static)

- `Runtime::windows_` (`std::vector<WindowSlot>`) 持有 C++ 窗口槽位；`cocoa_platform.mm` 启用 ARC，`CocoaWindow::window_` 是隐式 strong 的 `NSWindow*`。反汇编确认析构在 `close` 后还有 `_objc_release(window_)`。因此问题不是“C++ 完全没持有 NSWindow”，而是 `releasedWhenClosed=YES` 时 AppKit 可在 close 时提前释放，使后续消息中的对象状态失效，且槽位没有随真实关窗同步移除。
- `WindowSlot` 字段声明顺序为 `window -> webview -> ipc -> metrics_panel -> strings/... -> dirty`；析构逆序，因此 C++ 侧为 metrics panel、IPC、WebView、最后 `CocoaWindow`。`CocoaWindow::~CocoaWindow` 先清 delegate 的 block，再向 `window_` 发 `close`。
- `Runtime::~Runtime` 先停单实例、辅助功能、dev reloader、executor，再 `windows_.clear()`；`assets_` 与 `platform_` 的声明在 `windows_` 之前，所以按逆序在槽位之后析构。
- 原生 `NSWindow.delegate` 为 weak。框架 `CocoaWindow` 强持有 `FnsWindowDelegate`，但 Mote 主窗口在 `initWithRuntime` 中把 delegate 替换为 shell，并显式 `releasedWhenClosed=NO`。Mote 的 `shells` 数组强持有 shell；`NSWindowWillClose` 后 app controller 将 shell 移除，shell dealloc，window delegate 随 weak 引用变 nil。Runtime 的窗口槽位并不在此时删除，退出析构仍会对已 close 的主窗口再发一次 `close`，只是 `releasedWhenClosed=NO` 使该指针仍有效。
- 关于窗不经过 Mote shell，未设置 `releasedWhenClosed=NO`；原生 close 后 NSWindow 可释放，而 `Runtime::about_window_index_` 与 `windows_` 槽位仍保留。退出时二次 close 因而可能访问悬空指针。
- Mote `main` 的 `gRuntime.reset()` 仅在 `run()` 返回时执行；`-[NSApp terminate:]` -> `exit` 路径中，全局 `gRuntime` 由 `__cxa_finalize_ranges` 析构。旧栈与该路径一致。

## Log Evidence

- 校准阶段（全局键盘/按进程名定位）产生无效或未执行样本，单独保存在 `results.jsonl`，不计入正式结论。
- AX-only 正式轮次：`results-ax.jsonl`；每轮先以 `EVAL ok=1` 与 `NATIVE title=... dirty=1` 确认脏状态，再执行直接菜单 AXPress / 窗口按钮动作。
- `close-cancel` 与 `quit-cancel-then-confirm` 均额外检查取消后进程仍存活且主窗口标题仍在；随后通过退出确认清理并记录最终退出码。
- `close-save` 检查 `MOTE_SAVE_AS` 临时文件存在及 `NATIVE save`，不是只验证进程退出。
- 旧崩溃 UUID `cdf69437-976f-3aab-a29c-3dc995b4bf37` 与本次 HEAD 测试二进制 `6cefbc19-a298-35e0-bde0-6607e9e57b14` 不同；但并行真实 Mote 已在当前代码重新链接后复现关于窗路径 5/5 SIGSEGV，因此“只是并行中间态”已被否定。

## Verification Conclusion

- AX-only 正式记录共 52 个进程，52 个有效，全部最终 exit 0；按被测 PID 匹配无任何新增 `.ips`/SIGSEGV。
  - quit-confirm: 10/10。
  - quit-cancel-then-confirm: 11/11；每轮先确认取消后主窗口仍在，再确认退出。
  - close-discard: 10/10。
  - close-save: 10/10；每轮临时文件均为 11 字节，日志有 `NATIVE save`。
  - close-cancel: 11/11；每轮先确认取消后主窗口仍在，再用退出确认清理。
- 结论边界：有脏主窗口的保存/不保存/取消及退出确认未复现崩溃，但这不是对所有脏状态、多窗口或真实保存面板的全量证明；保存分支使用 `MOTE_SAVE_AS`，取消/确认使用 AX 直接动作。
- 稳定复现的必要条件是“已关闭的关于窗仍留在 Runtime 槽位”，不是 dirty 本身。修复应由并行生命周期分支处理：统一窗口 close/所有权语义，或在 `windowWillClose` 时同步失效/移除槽位，并覆盖关于窗回归测试。

## Final Evidence Gate

- Evidence Sources: `/tmp/fenestra-dirty-evidence/results-ax.jsonl`（52 条）、`results.jsonl`（校准，不计入正式结论）、`ax-*.log`、按 PID 匹配的 `~/Library/Logs/DiagnosticReports/*.ips`、并行 `/tmp/fenestra-exit-repro.cE7QbH/debug-cocoa-exit-segv.md`。
- progress_status: complete-investigation-no-fix
- Hypothesis Conclusions: D1 REJECTED as necessary cause for tested main-window path；D2 REJECTED for tested branches；D3 CONFIRMED；D4 CONFIRMED。
- 本轮未修改业务源码、未提交；记录最终保存在 `/tmp/fenestra-dirty-evidence/debug-cocoa-exit-dirty.md`。
