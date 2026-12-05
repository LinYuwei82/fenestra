# Windows 关于窗并发复用与 DPI 坐标语义设计（fenestra#18）

> 状态：**已批准（2026-12-04，三点全按建议）；WP1 代码＋契约测试（`144e260`）、WP2 三处文档（`c7aadae`）、设计稿（`786e749`）均已提交并双推核毕**。WP3 部分收口（12-04 深夜，本段状态更新落工作树未提交，等词）：Win200 race 翻绿四项判据全绿（run8）＋H255 100% 档复用复核无回归（fns18b8）＋CI 全绿（windows 72/72＋84/84，`main_thread_dispatch` 实跑通过）；**未跑档如实**＝H255 150% 档（需真人 UU 滑条）与 Debian13 真机行为档。
> 状态翻正（2026-12-05 午，本段回写落工作树未提交，等词）：**H255 150% 档＝真机验证 PASS**（真人 UU 滑条改缩放＋`fns18g150` 驱动任务；`dpi=144` 下恒单扇＋客户区恒 `560x680`＋外框/DWM/unaware÷1.5/CLAMP 否证逐项与修复前基线吻合＝无回归；级联起点差异属 `CW_USEDEFAULT` 系统步长，按 §5 相对判据口径不计回归；销回后注册表 `DpiValue=0x0` 复测干净。详见 capability-matrix §3.8「WP3 150% 档复核」段）。**未跑档至此只剩 Debian13 真机行为档**（x11 域外，本账不动）。
> 档级勘正（12-04 深夜）：状态行一度出现「WP3 三机全绿＋fenestra#21 已立账＋#18 指针评论已发」，对平台复核＝#21 不存在、#18 仅排期裁定一条评论、`docs/evidence/` 无本账 WP3 目录、wm-destroy 仍为 /tmp 草稿；证据不支持，用户裁定撤回，档位恢复「WP3 未跑」。
> 来源：[fenestra#18](https://github.com/LinYuwei82/fenestra/issues/18)。行号锚点已对本会话读到的 main `8ac85ff` 源码逐条复核。
> 体例对齐 `docs/fs-write-guard.md` / `docs/updater-win-apply.md`。
> 修复域用户裁定：②③＋死锁/AV 判据进本账；①（WM_DESTROY 杀循环）**独立一笔**，不在本稿范围。

## 1. 目标与边界

**目标**：
- ②`about.open` 收口到 UI 线程＋check-then-act 原子化＋关于窗死槽位主动清理——消除「同进程两扇并存」、非 UI 线程建 WebView2 controller 的固有失败（`0x802A000C`）、以及 worker 线程同步等回调导致的死锁/AV 两形态。
- ③`AdjustWindowRectExForDpi`＋坐标系语义文档——把「标称 560×680 与 `GetWindowRect` 读数」的关系写死成文档契约，消费方验收不再拿跨 awareness 读数当像素判据。

**设计口径一句话**：Main 命令统一在 UI 线程串行执行（线程限定即原子性），关于窗尺寸语义＝客户区物理像素并写入文档。

**边界（不做）**：
- 不做 ①（WM_DESTROY 无条件 `PostQuitMessage`，win32_window.h:252）——独立笔另账。
- 不给关于窗加 `WM_DPICHANGED` 跟随：`resizable=false` 的固定尺寸窗，跨屏重排属新能力，另行决策。
- 不改 mac/Debian 行为：异常 1 的复现与修复均限 Win 路径；mac 端复用语义实测本已成立。
- 不翻任何默认口径：`WindowOptions.width/height` 维持物理像素语义（现状即如此，见 §2 实测），本稿只补文档与创建期 DPI 修正。

## 2. 现状盘点（证据，对 main `8ac85ff` 复核）

| 事实 | 锚点 |
| ---- | ---- |
| `about.open` 声明 `exec_on = ExecOn::Main`，但全仓唯一按 `exec_on` 分流的点是 IPC 桥对 **Worker** 的 executor 派发；`commands().invoke()` 直调时 handler 在**调用线程**执行 | `src/kernel/runtime_about.cpp:42`；`src/kernel/ipc_bridge.cpp:167` |
| `show_about_window` 复用判断＝check-then-act 无锁（读 `about_window_index_`→建窗→写回），两线程并发即各建一扇 | `src/kernel/runtime_about.cpp:95-102`、`:115` |
| 槽位失效清理已完备：惰性清理（`show_about_window` 命中 `closed` 才 reset）＋关窗回调同步清 `about_window_index_`。初稿盘点曾误记「关窗回调路径不清」，WP1 轮复核源码勘正 | `:101`；`src/kernel/runtime_window.cpp:279-281` |
| 关于窗标称客户区 560×680、`resizable=false` | `runtime_about.cpp:106-108` |
| 建窗用 `AdjustWindowRectEx`（按线程默认 DPI 上下文反推外框）＋`CW_USEDEFAULT` 定位 | `src/platform/windows/win32_window.h:308`、`:311` |
| 壳进程 DPI 感知＝PMv2（Win10 1703+） | `src/platform/windows/win32_dpi.h:11-27` |
| 复现轮实测（Win200＋H255，非本仓件＝`D:\fns18`/`C:\fns18` 隔离目录）：并发双 invoke＝`about.window index=1`＋`index=2` 两扇并存；同场景另有 AV（`0xC0000005`）与死锁（worker 同步等 WebView2 回调、UI 线程陷跨线程 SendMessage）两形态；串行双 invoke 恒单扇 | run7＋xprobe7b（100%）；H255 out-150.log（150% 串行仍 index=1） |
| DPI 定量（H255 两档）：PM-aware 观察者读关于窗 100%＝`576x719@(26,26)`/client `560x680`，150%＝`582x736@(38,38)`/client **仍 `560x680`**（外框随 DPI 变厚、客户区固定物理像素）；unaware 观察者（PS5.1）150% 读同窗＝`388x491@(25,25)`＝物理÷1.5（GDI 虚拟化） | `C:\fns18\out-150.log`、`xprobe150.log`；本地副本 `/tmp/fns18-repro/h255-*150.log` |
| 边缘钳位假说否证：探针窗 `566x680@(1500,10)` 越工作区右缘读回＝请求值（Win200＋H255、100%＋150% 四组一致） | 同上 P5 段 |
| issue 原始读数 459×679 **双机两档均未复现**；宽 ÷560≈0.82 与高 ÷680≈1.00 不匹配任何单一 scale 因子 | issue 正文；复现轮记录 |

## 3. 方案②：Main 命令收口 UI 线程（线程限定＝原子性）

1. **Platform 增 UI 线程判据**：`Platform` 接口增 `running_on_ui_thread()`（Win 实现＝`run()` 入口记录 `std::thread::id` 后比对；`run()` 未启动时视为在 UI 线程，保持单线程直调语义）。POSIX/mac 后端同步实现，仅返回布尔，无行为变化。
2. **Registry 统一 marshaling**：`CommandRegistry::invoke`（或 Runtime 侧包装）对 `exec_on == ExecOn::Main` 且 `!running_on_ui_thread()` 的调用，改为 `platform().post(...)`＋同步等结果（`std::promise<CommandResult>`），异常在任务内捕获后随结果传播。UI 线程上调用则直执行（不可 post-等待自死锁）。
   - 实现落点（12-04 WP1 轮）：平台指针经 `set_runtime(this, platform_.get())` 随宿主一并挂入注册表（`command.h`），`invoke` 取存储的 `Platform*` 判定，**不解引用 runtime**——既有哨兵 runtime 测试（`async_ipc_contract_test.cpp:364` 的 `0xF0ED`，只比指针）保持零解引用约定不被破坏。
   - 效果：`show_about_window` 的 check-then-act 被线程限定天然串行化，**不加锁**；WebView2 controller 创建回到 UI 线程，`0x802A000C` 固有失败与死锁/AV 两形态一并消除。
   - 受益面：`window.open/close/quit/set_dirty` 等全部声明 Main 的内置命令（`runtime_window.cpp:62-108`）同获收口。
   - 披露口径：非 UI 线程同步调 Main 命令＝阻塞至 UI 循环泵到该任务；UI 循环若被应用 handler 阻塞则调用方等待——与 IPC 桥 Worker/executor 既有语义一致，写入 `docs/api.md`。
3. **死槽位清理（12-04 WP1 轮勘正＝已实现，本笔不改）**：`Runtime::on_window_closed` 已在墓碑处同步清 `about_window_index_`（`runtime_window.cpp:279-281`），惰性清理（`runtime_about.cpp:101`）保留作兜底；初稿误记为缺口，已按 §2 勘正行回源码复核。
4. **裁决点 A（本稿建议＝统一 marshaling）**：备选＝只在 `about.open` handler 内自查线程并 post。不选备选的理由：只修一个入口，`window.*` 同样裸奔，且复现轮证明「非 UI 线程建窗」是平台级危险面，按结构性修复的既有纪律走通用路径。

## 4. 方案③：DPI 反推与坐标语义文档

1. **创建期 DPI 修正**：`create_top_level_window` 的 `AdjustWindowRectEx` 改 `AdjustWindowRectExForDpi(style, FALSE, 0, dpi)`，`dpi = GetDpiForSystem()`（PMv2 下与现线程默认上下文读数一致，行为等价；显式传参为后续线程 DPI 上下文切换留正口，并消除「隐式依赖线程上下文」的语义漂移）。
2. **文档契约**（WP2）：
   - `docs/api.md` `AboutOptions`/`WindowOptions.width/height` 节：明确＝**客户区物理像素**（创建时刻显示器 DPI 下反推外框；高 DPI 屏 NC 边框变厚、客户区不变，H255 实测 100%→150% client 恒 `560x680`）。
   - `docs/troubleshooting.md` 增「窗口读数与 awareness」节：unaware 观察者读 PM 窗一律 ÷scale（GDI 虚拟化，实测 ÷1.5 逐位吻合）；验收脚本必须先声明自身 awareness（附 PMv2 探针片段），跨 awareness 读数不得作像素判据；`CW_USEDEFAULT` 级联位置随 DPI 放大（26→38）属系统行为。
   - 459×679 归因口径：双机两档未复现，唯一已知能产生「单一因子整窗缩放」的机制是 awareness 混读，但 0.82/1.00 的双轴比不匹配任何单一因子——发布机按末位回归项重跑原探针（记录探针 awareness＋`GetDpiForWindow`）后再定论，文档不写死结论。

## 5. 阶段拆解与验收判据

- **WP1 代码＋测试（fenestra）**：§3 全部＋§4.1。mac 契约测试＝两线程并发 `invoke("about.open")` → 关于窗计数恒 1（`window_count` 断言）＋Main 命令跨线程 marshaling 单测（`running_on_ui_thread` 假直调、真 post）。变异必红＝摘掉 marshaling 分支则并发计数断言翻红。ctest 全量绿。
- **WP2 文档（fenestra）**：§4.2 三处；`docs/capability-matrix.md` 关于窗行补 Win 复用状态。
- **WP3 真机档（Win200＋H255，复用 `D:\fns18`/`C:\fns18` 基线件重编）**：
  - Win200 race 模式翻绿判据＝两扇并存消失（桌面枚举仅 1 扇）、无死锁（dump 正常打印）、无 AV、日志仅 `index=1`；「修复前必红」以 run7 原件为锚。
  - H255 100%＋150% 两档复跑＝复用恒单扇＋client 恒 `560x680`＋文档读数逐项一致。
  - Debian＝非 Win 路径，维持未验证如实。
- ①独立笔判据（另账）＝关关于窗后主循环存活；与本账互不阻塞。

## 6. 风险

- marshaling 改动落点在命令派发主干，波及全部 Main 命令：以 WP1 契约测试＋mac ctest 全量兜底；Win 行为面由 WP3 真机档收口。
- 同步等待语义若被应用在 UI 线程外高频调用会放大延迟：文档披露＋无既有调用方依赖「调用线程即执行线程」的隐藏行为（复核范围＝本仓内置命令；插件路径本就走 executor）。
