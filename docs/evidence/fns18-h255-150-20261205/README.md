# fenestra#18 — H255 150% DPI 真机验收（红绿配对，2026-12-05）

载体＝`C:\fns18` 隔离目录（非本仓 git 工作树）；驱动任务 `fns18g150`
（si_men console 会话 1、High IL）跑 `h255run150.cmd`。缩放经真人 UU 远程
（控制中心→显示屏1→缩放→150%）即时改，`dpi=144` 由探针 `GetDpiForWindow` 实证。

## 分档

- `out-150.pre-fix.log`／`xprobe-150.pre-fix.log`＝**修复前基线**（旧代次 exe，12-04 22:09 轮；本机留底为 `out-150.prefix.log`/`xprobe150.prefix.log` 后回传）。
- `out-150.fixed.log`／`xprobe-150.fixed.log`＝**修复代次**（12-04 23:30 `c7aadae` 重编 `fns18_repro.exe noclose`，本轮 12-05 午）。

## 判据（两档逐项对撞，均 dpi=144）

| 项 | 修复前 | 修复代次 | 结论 |
| --- | --- | --- | --- |
| 串行双 invoke | 关于窗唯一 hwnd | 关于窗唯一 hwnd（`index=1`） | 恒单扇，旧两扇缺陷不复现 |
| PM 观察者 client | `560x680` | `560x680` | 客户区恒定（#18③契约） |
| 外框 / DWM | `582x736` / `564x727` | `582x736` / `564x727` | 逐位一致 |
| unaware PS 探针 | `388x491`＝物理÷1.5 | `388x491` | GDI 虚拟化一致 |
| CLAMP 否证 | `566x680@(1500,10)` 读回＝请求值 | 同 | 钳位假说在 150% 依旧否证 |
| PS_BOUNDS / WORKING | `1067x600` / `1067x552` | `1067x600` / `1067x552` | 屏幕÷1.5 一致 |

唯一差异＝`CW_USEDEFAULT` 级联起点（关于窗 `38→76`、主窗 `114→152`）：属系统级联步长随
DPI 放大（见 `docs/troubleshooting.md`「窗口读数与 DPI awareness」§3），按设计稿 §5 相对判据
口径不计回归。尺寸三件套（外框/DWM/client）逐位吻合＝**无回归**。

## 编码与清理

- 日志为 GBK/UTF-8 混码原件，未转码入库（`*.log` 需 `git add -f`，`.gitignore:47` 全局吞）。
- 本目录为清理 `C:\fns18` 前的唯一留存档。销回 100% 后复测 si_men 注册表：
  `PerMonitorSettings\...\DpiValue=0x0`、`LogPixels`/`Win8DpiScaling` 均无值＝干净态。
