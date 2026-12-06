# fenestra #27 X11 webview 1 像素修法落地轮证据（Debian13，2026-12-06 10:03–10:35 CST）

工作分支＝`fns-x11` 仓 `fix/x11-webview-fill`，基线 `4c088bd`（fenestra 主干）。
建树目录隔离在 `~/fns-L2/`，未碰该机其他检出；site 钉 `b2bc0ae4e608e93c493f89eedf9e5c19b9f2db2f`
（`git archive` 干净导出，`desktop/src/main.cpp` 落盘 sha `f5e8f32f…` ＝ #14 档同 blob）。

| 项 | 值 |
| --- | --- |
| fenestra 基线 | `4c088bd`（`src/platform/linux/x11_webview.cpp` 原文件 sha `4e8518dd…` ＝ #14 证据钉 `32c533e` 同值 ⇒ gold 逐字节比对跨两基线有效） |
| 改后文件 | `x11_webview.cpp` sha `e078768c84abedfba0a419b27d4da6cb21c6e04be29bfd0ef08530918314f339`（pack_start＋两行注释） |
| 机件 | Debian 13 / g++ 14.2.0 / cmake 3.31.6（Makefiles）/ GTK 3.24.49 / webkit2gtk-4.1 2.54.3（`l2-env-versions.txt`） |
| 图形面 | Xvfb :95（1440x900x24，无 WM）＋`WEBKIT_DISABLE_COMPOSITING_MODE=1`＋`WEBKIT_DISABLE_DMABUF_RENDERER=1` |
| 壳构建 | `~/fns-L2/build-x11`（`cmake -S site/desktop -DFENESTRA_ROOT=$HOME/fns-L2/fenestra`），日志 `build-x11-cmake.log`/`build-x11.log` |
| 库构建 | `~/fns-L2/build-fns`（Release＋zstd），日志 `build-fns*.log`/`rebuild-fns.log` |

## 档位索引

### 修复态（pack_start TRUE,TRUE,0）

- `l2-run1-clickprobe-fixed.*`：pristine 壳桩＋修复库。exit **0**、`clicked=1 second_nav=0 stayed_on_app=1 conclusive=1 rejected=0`，4s。
- `l2-run2-wininfo-tree.txt`／`l2-run2b-wininfo-detail.txt`：toplevel `1280x800+0+0 IsViewable`；子窗 `1x1+-1+-1` 实测 **Class: InputOnly**＝WebKitGTK 常驻辅助窗（IME/表面助手），**不随 webview 分配变化＝不是有效判别器**（#14 档把它当原生佐证一环，本轮如实标注其局限，判别以页内几何＋点击为准）。
- `l2-run3-diag-innerheight.*`：插桩壳桩（`fns-L2-main-diag.cpp` ＝ #14 归档 `x11-clickprobe-diag-main.cpp` 原样）＋修复库。ready 负载 **`innerHeight: 800`**（修复前档案值 1）、**`elemAt: "fns-ext-probe"`**（修复前 null）、`clicked=1 rejected=2 conclusive=1`。
- `l2-run6-clickprobe-fixed-recheck.*`：插桩桩＋修复库复跑，同向。
- `l2-run10-fixed-gold.*`：pristine 桩＋修复库金路。报告 sha `7d64f03cb81b…`＝#14 档案 `x11-run1-gold-300s.report.json` **逐字节相同**；日志 `8290147…` 同。＝布局修复不改变 selftest 观测面。
- `l2-run12-fixed-clickprobe-final.*`：终态复跑，exit 0／`clicked=1 rejected=0 conclusive=1`。
- `fullctest.log`／`fullctest-final.log`：`xvfb-run -a ctest --test-dir build-fns` 全量 **85/85 Passed（100%，RC=0）**；`gtk_window_lifetime #67 Passed 0.22s`＝新断言实跑非跳过。
- `unit-fixed-green.log`：单测直跑，`webview allocation: 640x480`＋`ALL PASS`，RC=0。

### 变异还原态（单行还原 gtk_container_add）

- `l2-run7-reverted-gold-clean.report.json`＝还原库＋**pristine 桩**金路报告，sha `7d64f03c…` ＝档案原件逐字节；其日志/退出件因一次 `--selftest` 实参未达（ARGS 空，340s SIGTERM，改名 `l2-run7-argslost-sigterm.*` 留痕）改由 `l2-run7b-clean-gold.log`/`-exit.txt` 承担：exit 0、12s、日志 sha `8290147…`＝档案同值。
- `l2-run8-reverted-clickprobe-clean.*`：还原库＋pristine 桩点击探针＝红锚。exit **2**、`clicked=0 timed_out=1 rejected=0 conclusive=0`（与 #14 档 run12 形态一致）。
- `l2-run4-reverted-gold.*`／`l2-run5-reverted-clickprobe.*`：首轮还原档，报告仍逐字节 `7d64f03c…`；但当时 `main.cpp` 因 mv 保 mtime 未被重编＝跑的实为插桩桩二进制（run5 `rejected=1`＝24s 自击噪声可证）。**该两档不作主锚**，主锚＝run7b/run8；留档以存 mtime 坑全过程。
- `unit-mut-red.log`／`unit-mut-red2.log`：还原库单测红锚。`webview allocation: 640x1`＋`FAIL …: height >= 400`，RC=1；`red2`＝修掉测试自身二次 destroy 的 Gtk-CRITICAL 后复跑，红因不变。

### 脚本与插桩件

- `fns-L2-case.sh`／`fns-L2-click.sh`：#14 归档复跑配方改路径（`~/fns-L2`、`:95`）。
- `fns-L2-main-diag.cpp`：#14 归档插桩 main 原样。

## 因果链小结

同一 site 壳／同机／同 env 下，唯一翻转 `x11_webview.cpp:39` 一行：
`clicked 0↔1`、`conclusive 0↔1`、`innerHeight 1↔800`、`elemAt null↔命中`；
金路报告三态（还原-pristine／还原-diagstub／修复-pristine）均与 #14 档案逐字节相同＝该行不参与 selftest 行为，红绿翻转完全由它承担。

## NEW_WINDOW_ACTION 实测（评估件，本笔不改行为）

- 该机头文件（webkit2gtk-4.1 2.54.3，`/usr/include/webkitgtk-4.1/webkit/`）：
  `WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION` 存在（`WebKitWebView.h:108`）；
  `WebKitPolicyDecision.h` 公有 API 仅 ignore/request/default 四件，**新窗决策对象无任何 URI 访问器**
  （`grep -rn NewWindowPolicyDecision` 0 命中）⇒ 在 `on_decide_policy` 内拿不到目标 URL。
- 可落点＝`create` 信号（`WebKitWebView.h:260`，载荷 `WebKitNavigationAction*`，经
  `webkit_navigation_action_get_request()` 取 URI），与 Windows `NewWindowRequested` 同形。
- 全库 `git grep '"create"'` 于 `src/platform/linux/` 0 命中（复核＝本轮）。

## 未覆盖

- 物理鼠标真点／真 WM 会话（承 #14 未覆盖项，本轮同口径）。
- mac/windows CI 面＝该 TU 不在其编译分支（CMakeLists 平台门），本笔改动对其无编译影响，最终确认在 CI 定账。

## 入库追记（2026-12-06）

本目录为 `/tmp/fns-L2-evidence/` 工作副本的入库真源：整档 71 件＝原件 70 件
（`diff -r` 逐字节全等复核通过）＋ `MANIFEST`（70 件 sha256，名称未填充空格，
`shasum -a 256 -c MANIFEST` 全 OK）。原始证据件一律未转码、未改写。

## 勘误追记（2026-12-06 提交后复核笔）

上方档位索引把 run3 档写成含「ready 负载 `innerHeight: 800`／`elemAt`」——归属错位：
run3 四件不含负载字段（该轮只收结论线，非漏采），负载字段盘上载体＝run6
`l2-run6-clickprobe-fixed-recheck.click-probe.json`（`"innerHeight":800`／
`"elemAt":"fns-ext-probe"`）；修复前 `innerHeight:1` 同字段原件在 #14 档案 run13。
run3 仅保结论线 `clicked=1 rejected=2 conclusive=1`。其余 69 件未动，MANIFEST 已随
本追记重算。
