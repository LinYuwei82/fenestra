# fns18 · Win200 关于窗 race 红绿配对（D:\fns18 清理前归档）

> 来源：[fenestra#18](https://github.com/LinYuwei82/fenestra/issues/18) WP3 真机档的 **Win200 侧**证据（H255 侧红绿配对见 `docs/evidence/fns18-h255-150-20261205/`，150% DPI 档见同目录）。
> 归档动机：#18 关账评论引用「红锚 out-run7.log 留存 `D:\fns18`」，本机目录删除前将红绿锚件＋复现器源码入仓，此后 `D:\fns18` 已清。
> 机台：Win200（`pc@192.168.2.200`），100% 缩放，1920x1080；隔离构建目录 `D:\fns18\build`（件可按 `repro_main.cpp`＋`CMakeLists.txt`＋fenestra main 代次重编，无需留 build 树）。

## 驱动链

- `run7.cmd`／`run8.cmd`：拉起 `repro_main`（mode=noclose+race，双线程并发 `invoke("about.open")`），窗口探针（EnumWindows＋类名/标题/GetWindowRect/GetClientRect/DWM/`GetDpiForWindow`）随日志打点，末行 `WAITFILE`＋`DONE` 哨兵收口。
- `xprobe.ps1`：PowerShell 5.1 **unaware** 观察者（`PS_PROC awareness=0`），独立交叉验证桌面枚举计数。

## 红绿判据表

| 判据 | 修复前（红锚） | 修复后（绿锚） |
| ---- | ---- | ---- |
| 并发 `about.open` 窗口计数 | `out-run7.log`：`about.window index=1`＋`index=2` 两扇并存 | `out-run8.log`：全程仅 `index=1`，P0.5/P1/P3 三阶段 `window_count=2`（主窗＋**恒单扇**关于窗） |
| 非 UI 线程建 WebView2 | `out-run7.log`：`webview.controller_failed` ×2（HRESULT `0x802A000C`） | `out-run8.log`：零 `controller_failed` |
| 死锁／AV | 复现轮另有两形态记录（见设计稿 §2） | `out-run8.log` 正常走到 `DONE8`，无崩溃 |
| unaware 观察者交叉验证 | `xprobe7b.log`：枚举到 **两扇** 「关于 F18」（`576x719@(26,26)`＋`@(52,52)`） | `xprobe8.log`：仅 **一扇**（`576x719@(234,234)`） |
| 客户区语义（对照 H255 §4） | — | `out-run8.log` DETAIL：`client=560x680` 恒定（外框 `576x719`、DWM `562x712`） |

## 编码与原件说明

- `out-run7.log`／`out-run8.log`／`repro_main.cpp` 等＝UTF-8 可控输出；`xprobe7b.log`／`xprobe8.log` 标题中文为 **GBK 原始字节**（Read 显示 U+FFFD 属预期），未转码写回，判据看 ASCII 数字行与标题半角锚点。
- 全部 `.log` 需 `git add -f`（仓库 `.gitignore:47` 全局吞 `*.log`）。
