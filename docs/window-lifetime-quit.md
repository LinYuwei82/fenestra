# 窗口生命周期与 quit 语义设计（fenestra#21 ＋ #22 合设计、分账验收）

> 状态：**已批准（2026-12-05，词「批准设计稿 开始 #21 动码」）；#21 代码＝`507bff9`、设计稿＝`f9463c4`，已双推核。真机轮（12-05）：两机变异定档拿到后暴露三处修复（CMake include／quality 格式／win32 测试时序重设计）＋WP4 文档轮（api 末窗契约节、troubleshooting「关闭副窗后主窗冻结」、capability-matrix §3.8 dated 段）已落工作树未提交（等词）；mdpad 接线复核（只读）＝无旧「关任意窗即退」依赖，`window.close` 判据按窗 index 过滤、quit_guard 不涉存活集合，无发现不改笔**。
> 实施勘正（12-05，#21 动码轮）：①契约并非新立——`set_exit_on_last_window_closed` 既有（`platform.h:86`，默认 YES，内核 `runtime.cpp:170` 已接线直通），仅 cocoa 实现；本轮＝win32/x11 补实现＋接口注释升级为三后端契约，未新增 API。②契约测试形态＝真实窗＋真实消息循环的每后端用例（`tests/win32_window_lifetime_test.cpp` 会话 0 可跑；`tests/gtk_platform_lifetime_test.cpp` 无 X 返回 77 跳过），非 §4 所写 LoopPlatform 假平台——销毁判定在各后端 wndproc/destroy 信号内，假平台测不到。win32 侧「修复前必红」为推理判定（旧码副窗销毁即 WM_QUIT，第二拍任务必不执行），变异实测＝推送后 CI 或 Win200 真机档。
> 真机轮勘正（12-05，Win200＋Debian13 变异实测）：②的推理判定**被变异件证伪**——`win32_window.h` 回退无条件 `PostQuitMessage` 后原「销毁后嵌套 post」测试仍绿＝**PostQuitMessage 之后经 PostThreadMessage 补投的 kTaskMessage 会先被泵出，WM_QUIT 滞留到队空才令 GetMessage 返回 0**（泵不中断），嵌套 post 抓不到旧缺陷。测试重设计＝**泵启动前销毁副窗（旧码下 WM_QUIT 已排队，run() 立返）＋独立线程延迟 500ms 投递判活任务**；场景 3 加反向锚（末窗销毁后晚投任务必不执行）。定档：Win200 修复后 ok／变异件 3 FAIL（红锚 `D:\fns21\mutant21.log` 系旧版，新版红＝direct 日志 DRC=1）；Debian13 Xvfb 修复后 ALL PASS／变异件（destroy 无条件 quit）FAIL＋段错误退出 139＝真机行为档。另两处 CI 暴露缺陷已修：`gtk_platform_lifetime_test` include 缺 `${CMAKE_BINARY_DIR}/generated`＋`${WEBKITGTK_INCLUDE_DIRS}`（ubuntu Build 红＝Debian 首红同因）；三文件 clang-format 收行（quality 格式红）。f9463c4 CI 其余：macos success、perf ubuntu 转绿（印证前轮红＝抖动）、win32 行为档＝windows job 待完。
> 来源：#21（WM_DESTROY 无条件 PostQuitMessage，关任意副窗杀主循环）＋ #22（非 UI 线程 `Runtime::quit()` 在 win32 无效）。两笔同属「quit 语义＝线程限定 × 窗生命周期」问题域，合设计避免互相踩踏；WP 与验收判据保持独立。
> 体例对齐 `docs/fs-write-guard.md` / `docs/updater-win-apply.md` / `docs/about-window-win-dual-dpi.md`。

## 1. 边界

- 本稿只收「谁有权让主循环退出、在哪个线程退出」；不涉 #18② marshaling 本体（已落 `144e260`）、不涉关于窗复用逻辑。
- 与 #18 的耦合点唯一：race 场景「关一扇再开」变体必踩 #21，故 #18 该变体验收以 #21 落地为前置（#18 主体判据不受影响，互不阻塞）。

## 2. 现状（源码逐条复核，main=`b77d67f`）

### 2.1 窗销毁 → 退出（#21 域）

| 后端 | 行为 | 锚点 | 语义 |
| --- | --- | --- | --- |
| win32 | `WM_DESTROY` 先跑 closed_handler（同步墓碑），后**无条件** `PostQuitMessage(0)` | `win32_window.h:242-255` | 关任意顶层窗＝杀主循环 ✗ |
| x11gtk | `on_window_destroy` 从 `windows_` 摘除后**无条件** `gtk_main_quit()`（且置 `quit_requested_=true`） | `x11_platform_gtk.cpp:235-247` | 同病 ✗（#21 立账时未知，见 §6） |
| cocoa | `applicationShouldTerminateAfterLastWindowClosed` 枚举**可见真窗口**（排除 IME 辅助窗），无则 terminate | `cocoa_platform.mm:59-81` | 末窗关闭才退 ✓＝基准语义 |

复现证据＝#21 正文（Win200 run1：`about.open` → `WM_CLOSE` → 主窗全冻、post 永不执行）。
非框架窗不受影响：`SoWB_*`（WebView2 宿主）、IME 类窗走各自 wndproc，不进 `FenestraWindow` 过程。

### 2.2 quit 调用的线程限定（#22 域）

| 后端 | `quit()` 实现 | 非 UI 线程直调 | 锚点 |
| --- | --- | --- | --- |
| win32 | 裸 `PostQuitMessage(0)`（投递**调用线程**队列） | WM_QUIT 永不达 UI 循环＝挂死 ✗ | `win32_platform.cpp:102` |
| x11gtk | 循环已跑＝idle 回调 `gtk_main_quit`；未进循环＝置 `quit_requested_` 由 run() 直返 | ✓ 已自带 marshaling＋run 前分支＝基准形态 | `x11_platform_gtk.cpp:77-84` |
| cocoa | `[NSApp stop:]`＋postEvent 空事件唤醒 | `stop:`/`postEvent` 受 AppKit 主线程规则约束，非主线程行为未实测 ? | `cocoa_platform.mm:288-301` |

内核直通：`Runtime::quit()` 无 marshaling（`runtime.cpp:377-381`）。实测证据＝#22 正文（run8：actor 线程 quit → WAITFILE end 后进程挂起，taskkill 收口）。

## 3. 修法提案

### 3.1 #21：末窗销毁才退（三后端统一契约）

- **契约上提**：`Platform` 接口注释（`include/fns/kernel/platform.h`）明文「任一框架顶层窗销毁 ⇒ 仅当无其余存活框架窗时循环退出」，与 cocoa 现状对齐；文档进 `docs/api.md` 窗口生命周期节。
- **win32**：`Win32Platform` 增设存活窗集合（x11 `windows_` 同型）——`create_window` 登记；`Win32Window` 构造期接一条销毁回拨（不持 Runtime，层级不反超），`WM_DESTROY` 墓碑后通知平台摘除，**集合空才** `PostQuitMessage(0)`。显式 `quit()` 路径（`win32_platform.cpp:95` 语义）不变。
- **x11gtk**：`on_window_destroy` 的 `gtk_main_quit`/`quit_requested_` 改为 `windows_.empty()` 后置位。
- **cocoa**：现状即基准，只补契约测试锚定行为。

### 3.2 #22：quit 线程限定收口（win32 先行）

- **win32**：照 x11 形态——run 已起＝`tasks_.post` 复用 `kTaskMessage` 通道（`win32_task_queue.h:35` PostThreadMessage 本就投绑定线程）在 UI 线程执行 `PostQuitMessage`；run 未起＝`quit_requested_` 标志，`run()` 入口先检即返 0。**fire-and-forget**，不接 promise（quit 兑现后 future 语义反成死锁面）。
- **cocoa**：非主线程 quit 实测（`dispatch_async` 主队列 vs 直调），按结果决定是否加同款转发；未实测前不下结论。
- **内核**：`Runtime::quit()` 维持直通——marshaling 收敛在平台层（三后端各自语义已各异，内核再包一层会双重转发）。

## 4. 工作包与验收（两笔独立）

**#21**：WP1 批准本稿 → WP2 win32 存活集合＋x11 空集判据＋契约上提 → WP3 契约测试（LoopPlatform：主＋副销毁副→循环存活、post 可执行；销毁末窗→run 返回）→ WP4 文档（api 生命周期节＋capability-matrix §3.8 追加 dated 段＋troubleshooting 副窗关闭节）→ WP5 真机（Win200 桌面关关于窗→主窗可操作→重开单扇；Debian13 同型；mac 现状锚定）。
**#22**：WP1 批准 → WP2 win32 quit 转发（post＋run 前标志）→ WP3 契约测试（actor 线程 quit→run 返回；装配期 quit→run 直返）＋cocoa 探针实测记录 → WP4 真机（race/noclose 两模式 actor quit 自然退出 exit 0，撤销复现件 taskkill 兜底路径）→ WP5 文档。
序位建议：#21 ＞ #22（#21 解除 #18 变体前置；#22 影响面仅非 UI 直调 quit 的调用方）。两笔代码分提交，判据分档如实。

## 5. 风险与不变量

- 行为翻正＝「关副窗不再杀循环」；依赖旧缺陷（关任意窗即退）的调用方需改显式 `quit()`——mdpad 接线复核归 WP4 文档轮，发现即报不私改。
- 存活集合只计 `FenestraWindow` 类窗；WebView2 宿主/IME 幻影窗不入集合（`SoWB_*` 先例已在复现日志观察）。
- `PostQuitMessage` 语义保持＝run() 返回 `msg.wParam`＝0，与显式 quit 路径一致；不引入第二套退出码。

## 6. 立账后增量发现（待用户裁，勿静默扩账）

- **#21 正文写「改动限 Win 后端」**，本轮源码复核证实 x11gtk `on_window_destroy`（`x11_platform_gtk.cpp:245`）同样无条件 `gtk_main_quit`＝同缺陷。**已裁（12-05，词「x11gtk 扩进 #21 不拆」）：扩进 #21 双后端修复域，不拆独立半账**；#21 已发 dated 范围勘正评论，正文留档不删。
- **#22 正文未提 cocoa**；§3.2 将 cocoa 定为「实测后定论」观察项，不预设修法。实测已落＝见 §7。
- 既有 flake/观察项不带入本稿判据（`cocoa_window_lifetime`、`directory_smoke`，见 #18 WP1 收口记录）。

## 7. cocoa quit 实测段（2026-12-05，#22 WP3 探针档）

一次性探针（`docs/evidence/fns22-20261205/mac/`，每进程一场景＋15s 看门狗）两半结论：

- **run 已起＋非主线程 quit＝绿**：actor 线程 500ms 延迟直调 `quit()` → `run()` 返回 0、窗未销毁。`[NSApp stop:]`＋postEvent 跨线程受得住＝**无需 win32 同款转发层**。已固化 `tests/cocoa_quit_threading_test.mm`（TIMEOUT 60；本机 ctest 81/81）。
- **装配期（run 未起）quit＝挂死**：主线程与 actor 线程直调同型——`stop:` 对未启动的 run loop 无持久状态，随后 `[NSApp run]` 永不返回（看门狗 kill rc137，空日志＝未返回本体证据）。＝与 win32 旧缺陷同族的 **pre-run 洞**，win32 已用 `quit_requested_` 置旗修掉，cocoa 侧对应修法＝同款置旗＋`run()` 入口直返（或 run 起后补投 stop）。

**待裁**（原文留档）：§3.2 对 cocoa 的字面授权止于「按实测结果决定是否加同款**转发**」——实测已否定转发需求，但暴露的 pre-run 置旗修复超出该字面措辞。裁定选项＝①本轮 cocoa 补置旗（小改，同 win32 形态）＋契约用例扩 pre-run 场景；②挂观察项另立独立笔。

### 7.1 裁定落码（12-05，词「继续干不要停直接修完为止」＝选项①）

- **cocoa**：`quit()` 拆两支——run 已起＝`stop_and_wake()` 直投（绿档维持，无转发层）；run 未起＝`quit_requested_`（`std::atomic<bool>`）置旗＋置旗窗口期双检补直投；`run()` 入口先记线程再判旗直返 0。与 win32/x11 同形态，三后端 pre-run 语义对齐。
- **契约用例**：`tests/cocoa_quit_threading_test.mm` 扩为三场景（actor 延迟 quit／装配期主线程 quit／装配期 actor quit），TIMEOUT 60＝hang 超时判红形态。
- **红绿配对**：变异件＝`quit()` 回退旧形态（无置旗直投 stop）→ `cocoa_quit_threading` **Timeout** 判红（`mac/ctest-cocoa-mutant.log`）；复原 Passed 1.01s（`mac/ctest-cocoa-good.log`）；同轮全量 ctest 81/81 绿。
- **接口契约上提**：`platform.h` `quit()` 注释明文「任一线程可直调；run 已起＝停循环不销毁窗；run 未起＝置旗 run 直返；fire-and-forget」＝三实后端同契约。
- 档位＝mac 本机真机（物理桌面）契约 exe＋变异必红；本笔 cocoa 文件 mac-only，Windows/Debian 不涉及；CI mac job 自推送起。
