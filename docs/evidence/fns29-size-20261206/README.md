# fns29-size-20261206 — 平台补测 × 交付产物 × 反向锚 × 真机验收（#29 追赶项 G 续档）

车道 L3。基线 `origin/main@4c088bd`（分支 `evidence/size-ladder`，未 push）。
前置档：`docs/evidence/fns-size-20261206/`（同机 mac arm64 裸可执行四档 ladder，已入库 `4c088bd`）。

> 红账声明：`4c088bd` 的 CI 红账仍红（`perf (windows-2022)` 比值门测设缺陷，
> 真源 `docs/perf-gate-history-median.md` §6，属待裁项，非本车道修法）。本档不称任何树「全绿」。

## 索引

| 文件 | 内容 | 验证机 |
|---|---|---|
| `windows-size-ladder.md` | Windows 同机 fenestra×Tauri ladder（裸 exe 三件套）＋ MSVC 编译档实证书证 ＋ strip 等价档 no-op 发现 | pc@192.168.2.200 |
| `delivery.md` | 交付产物面：mac .app/DMG/ZIP/TGZ × Win portable/ZIP/NSIS/MSI × Tauri 对照包，口径分列 | 本机 mac ＋ Win200 |
| `reverse-anchor.md` | dead_strip 反向锚扩面：ipc_smoke 注册剥离变异 ×（mac＋Windows 双平台）红绿闭环 | 本机 mac ＋ Win200 |
| `real-machine-acceptance.md` | #12 真机验收补齐：平台×能力×验证层级表（mac 关窗驻留/末窗退出/update/relaunch/protocol＋盲区行显式） | 本机 mac |

## 同机性证明锚

- Windows：`D:\fns29-tree`（fenestra `4c088bd` 平铺 layout 克隆）与 `D:\fns29-tauri-win\{z,s,def}`（Tauri 2.13.0 手写最小工程）同机同盘构建；MSVC 14.44.35207、同一 `cmake -E tar` 打 zip。
- mac：本机 arm64；`/tmp/fns29-app`（fenestra 应用）与 `/tmp/fns29-tauri-mac`（Tauri 2.13.0）同轮构建。

## 未跑面（如实登记，不补数）

| 面 | 状态 | 原因 |
|---|---|---|
| Debian13 平台 ladder／交付面（AppImage/DEB/TGZ 实产）／反向锚 Linux 面 | **未跑** | 机器时段硬约束：Debian13 L2 优先，动前须与收口会话确认 L2 已让出；本车道未获确认，挂起等裁 |
| Linux 会话结束（#12 验收行） | 引用既存档 | `docs/verification/session-end-2026-12-03.md`（非本轮实测） |
| Windows Tauri 安装器 bundle（MSI/NSIS 对照） | 未做 | Tauri 平铺 layout 未启用 bundle；对照止步裸 exe＋同工具 zip |
| Windows MSI（fenestra） | 该平台不产出此形态（本机） | WiX 未安装；已显式登记而非跳过 |
| odoc/深链接 真机记录（#12） | 盲区行 | showcase 面属本车道边界外（`examples/showcase_*` 禁碰）；指针 `docs/evidence/fns11-showcase-20261206/` |

## 远程残留（清理清单，本轮未删，留待清理词）

Win200：`D:\fns29-tree`、`D:\fns29-tauri-win`、`D:\fns29-app-win`、`D:\fns29-out-win`、
`D:\fns29-mut*`（exe/主源/mutrun 目录）、`D:\fns29*.cmd`、`D:\fns29*.log`、`D:\fns29-tzip`、`D:\fns29-tauri-z.zip`。
计划任务 `fns29*` 已全部删除并复核 0 命中（2026-12-06 12:4x 实测 `schtasks /Query | grep -ci fns29`＝0）。
本机：`/tmp/fns29-*`（证据抄件已入本档，原件在盘）。
