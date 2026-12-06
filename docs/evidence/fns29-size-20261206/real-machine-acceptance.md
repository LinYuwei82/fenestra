# #12 真机验收补齐（平台×能力×验证层级）

层级口径：**U**＝单测/注册面；**E**＝子集 e2e 真跑；**G**＝真机 GUI（真实窗口/真人路径）；**M**＝盲区（显式登记，不冒充）。
本轮全部在 mac 本机 arm64（fenestra `4c088bd` 树）；Windows/Linux 行见文末表。
红账声明：本档引用任何 CI 数据不得写「全绿」——`4c088bd` perf 门红账仍在（`docs/perf-gate-history-median.md` §6，待裁项）。

## mac 行

| 能力 | 层级 | 判据与原始账 |
|---|---|---|
| 关窗驻留（无桥页面点关闭＝不退出） | **G** | 423B 同源自带前端（Tauri 风格 JS，fenestra 面上 bridge 未注入＋内联脚本被 CSP 挡）AXPress 关闭钮后：`/tmp/fns29-close-default.log` 含 `csp.violated`（script-src-elem）＋两次 `window.close_requested`＋**无 `window.closed`**，进程驻留。语义＝`Runtime::on_close_requested` 只发事件不自动关窗（`src/kernel/runtime_window.cpp:260-267`，#19 拦截设计），页面不消费即永久驻留——**这是合同行为不是缺陷**，验收点在此。 |
| 末窗退出（消费 close_requested 后真关） | **G** | `closemin` 应用（`frontend/close.js` 经随包 `fns-ipc.js` 监听 `window.close_requested` → `invoke("window.close")`；`src/main.cpp` 加 `runtime.security().allow("window.close")`）：exe 1,097,400 `bfc9cc991dae9f51fbf357e859af3b8d00f0e29a1e2167c2234b62e14a89da23`；真实 GUI 按压关闭 → `/tmp/fns29-closemin-run2.log` `window.close_requested`→`window.closed`，进程 ≤4s 退出。 |
| 更新链（check→download→verify→apply 阶段机） | **E** | `update_smoke`（自足 fake-HTTP＋固定 Ed25519 向量；需 `FENESTRA_ENABLE_UPDATER=ON`＋`FENESTRA_BUILD_TESTS=ON`）：二进制 1,210,560 `276333b981e8ec2aaa73a68b4087e44dfb4a4ca04f54e2dc44dafc2f1f28b53e`；`/tmp/fns29-upd-run.log` 尾行 **`update_smoke: OK`**。 |
| 更新后 relaunch | **U/E** | `apply_test`（102,232 `39a55d7a21c68e1aaf0deaeb26086246673441ad3a5c78000a3fa741a6f15183`）含 `test_relaunch_argv`（execv argv 回环探针，子进程带 `--relaunched` 自证）：本轮盘上重跑 `/tmp/fns29-apply-relaunch.out`＝**`apply_test: ALL PASS`**。 |
| 协议注册面（command registration） | **U** | `protocol_registration_test`（56,024 `ad9a78a84dc36782181e87d892c1962d492abf1ecf44dff14c458bda3a4d10ea`）：本轮盘上跑 `/tmp/fns29-proto-run.out`＝`protocol registration verified`。同面在尺寸档另含 `--list` 注册表核对。 |
| odoc/深链接真机记录 | **M** | 本车道边界禁碰 `examples/showcase_*`；既有真机档指针＝`docs/evidence/fns11-showcase-20261206/`（WP-C mac e2e）。**盲区行**：odoc 深链接的逐平台真机按压记录仍缺（归 #12 真人五项口径）。 |

## 其他平台行（本轮状态如实）

| 能力 | Windows | Linux（Debian13） |
|---|---|---|
| 关窗驻留／末窗退出 | 未跑（本轮 mac 面收口；Win 侧 `cocoa_window_lifetime` 族另案） | 未跑（**L2 时段未确认，挂起等裁**——机器窗口硬约束） |
| 会话结束语义 | 未跑 | **M/引用档**：`docs/verification/session-end-2026-12-03.md`（既存档，非本轮实测） |
| 更新 relaunch | 真机 relaunch 面属执行链档（`docs` §11 台账，钉各自 sha） | 未跑（同一约束） |
| 反向锚 e2e | **E 已闭环**（见 `reverse-anchor.md` Windows 节：绿×2＋红＋后置） | 未跑 |

## 判据回读（子任务 4）

「mac 关窗驻留／末窗退出／更新链／relaunch／协议注册」五档全部落 **G 或 E/U 层级＋盘上原件**（日志/二进制＋sha256 如上）；
「Linux 会话结束」按既有验证档引用＋本轮未跑声明；「odoc/深链接」登记为盲区行并给指针。无一行以文档宣称冒充实跑。
