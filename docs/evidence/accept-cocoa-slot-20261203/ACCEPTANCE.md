# 真机验收：macOS 窗口槽位失效修复（2026-12-03）

- 关联修复：fenestra `7cd9c01`（分支 `macmini/fix-cocoa-window-exit-lifetime`，回归 `tests/cocoa_window_lifetime_test.mm`，全量 ctest 64/64）。
- 关联取证：`debug-cocoa-exit-dirty.md`、并行记录 `/tmp/fenestra-exit-repro.cE7QbH/debug-cocoa-exit-segv.md`（修复前关于窗路径 5/5 SIGSEGV）。
- 性质：本机（Apple Silicon，Darwin 24.6.0）真机自动化验收；不替代 Windows/GTK 平台结论（`set_closed_handler` 尚未在两端接线）。

## Baseline

| 项 | 值 |
|---|---|
| fenestra 检出 | `878ea3b`（含修复 `7cd9c01`） |
| exit_repro 被测二进制 SHA256 | `740fe29209c33c1078361f1b00ef71ab70289c5331196bbfd178301467286e58`（重链修复后 `libfns_kernel.a`/`libfns_platform_cocoa.a`） |
| MoteFenestra.app（head-repro 重建）SHA256 | `3e2214b958e057e796103ec69862b1621d028e2b360c4270942930595fe6271f` |
| mote 源码 | HEAD `5ae8da9`；工作区未提交改动仅 docs/tests/tools，未触碰 `shell/`、`native/` 编译输入；构建日志 `mote-rebuild-fixed.log` 确认 `runtime*.cpp`/`cocoa_platform.mm` 重编 |
| 对照（修复前） | `exit_repro_pre_fix_backup`（同目录，SHA 不同）与 `mote/build/fenestra-verify` 17:59 旧包（`nm` 无 `on_window_closed` 符号） |

## 结果

| 层级 | 场景 | 轮数 | 结果 |
|---|---|---|---|
| exit_repro（修复后） | terminate-clean / dirty-confirm / dirty-cancel / close-last-clean / close-last-native / terminate-after-about / close-about-terminate / close-about-native-terminate ×10 | 80 | 全部 exit 0；无超时；按名匹配无新增 `.ips`（`results-accept.jsonl`） |
| MoteFenestra（修复后，注入自动化） | about 开→原生关 ×3 后 terminate（clean）×5 | 5 | 全部 exit 0，0 `.ips`（`results-app.jsonl` 第 3 行起） |
| 同上 | about 连开两次探槽位（reuse）×5 | 5 | 全部 exit 0；`REUSE_OPEN_2 about_count=1`（复用生效，修复前为 2） |
| 同上 | dirty 主窗（`EVAL ok=1`+`dirty=1` 确认）+ about 循环后 terminate ×5 | 5 | 全部 exit 0，dirty 每轮确认 |
| MoteFenestra AX 轮（有脏主窗） | quit-confirm 5（另 1 无效轮）、quit-cancel-then-confirm 5、close-discard 5、close-save 5、close-cancel 5 | 25 有效 + 1 无效 | 全部最终 exit 0、0 `.ips`；close-save 每轮 `MOTE_SAVE_AS` 文件 11 字节且有 `NATIVE save`；取消类每轮确认窗口仍在（`results-ax-accept.jsonl`） |

无效轮单列：`quit-confirm` r001 `quit-confirm-dialog-missing`（退出对话框 6s 等待窗口内未出现，runner 以 SIGTERM 清理，exit −15，非崩溃），补跑 r006 有效。计入有效数的 quit-confirm 为 r002–r005 + r006。

## 灵敏度对照（证明验收流程能抓到该缺陷）

- 修复前 `exit_repro_pre_fix_backup close-about-terminate`：exit 139（SIGSEGV），日志 `control_pre_fix-close-about-terminate.log`，崩溃报告 `exit_repro_pre_fix_backup-2026-12-03-224339.ips`。
- 修复前 MoteFenestra + 本验收注入 cycle 流程：2/2 exit −11，崩溃报告 `MoteFenestra-2026-12-03-224610.ips`、`MoteFenestra-2026-12-03-224619.ips`（对照轮的 stdout 日志随后被正式轮同名文件覆盖，以 results-app.jsonl 前两行与 `.ips` 为准）。

## 结论与边界

- 关于窗关闭后退出路径（修复前稳定复现 SIGSEGV 的必要条件场景）在框架 harness 与真实 MoteFenestra 上合计 25+ 轮无崩溃、无新崩溃报告；关于窗复用与槽位失效在 app 级可观测（`about_count=1`）。
- 有脏主窗 5 场景延续上轮结论，在修复后构建上 25 有效轮全部正常。
- 边界：自动化经注入/AX，非人工点击；未覆盖真实 NSSavePanel 全流程、多窗口并发关闭、睡眠唤醒后退出；Windows/GTK 关闭通知未接线。`debug-cocoa-exit-dirty.md` 状态可转为已验收（macOS）。
- 复现材料：本目录 `run_about_accept.py` + `quiet_about_cycle.mm`（验收用注入）、`run_mote_dirty_ax.py`（AX 轮副本，输出指向本目录）。
