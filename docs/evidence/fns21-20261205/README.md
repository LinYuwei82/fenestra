# fenestra#21 修复轮真机证据（2026-12-05）

来源＝Win200 `D:\fns21`／Debian13 `~/fns21` 隔离构建目录（两机目录已在证据收口后删除，本目录为唯一留存档）。构建件＝fenestra main `507bff9`＋测试重设计（修复批 `7172806` 内容）。

## win200/（VS 17 2022，Debug，会话 0 直跑）

- `cfg21.log`／`build21.log`／`ctest21.log`＝配置／构建／ctest（100% tests passed out of 1）。
- `direct21.log`／`direct21c.log`＝重设计后修复件直跑 `ok`（rc=0）。
- `mutant21.log`＝**旧版测试＋变异件＝`ok`**——判活断言对旧缺陷真空的证物（机制翻案锚，见设计稿「真机轮勘正」段）。
- `mut21d.log`＋`build21d.log`＝**新版测试＋变异件（`win32_window.h` 回退无条件 `PostQuitMessage`）＝FAIL×3（:79 判活／:81 is_open／:111 开关关销毁全窗仍存活），DRC=1**＝变异必红盘上锚。
- `direct21d.log`＋`build21e.log`＝变异复原后修复件复跑 `ok`，DRC=0（红绿同批配对）。

## debian13/（Unix Makefiles，Xvfb 非物理桌面，如实注明）

- `cfg21.log`／`build21.log`＝首红记录（gtk 测试 include 缺 `generated`＋`WEBKITGTK_INCLUDE_DIRS`，同 CI ubuntu 首红互证）。
- `cfg21b.log`／`build21b.log`／`ctest21b.log`＝include 配平后构建绿＋ctest 100% passed（修复件行为档）。
- `mutant21.log`＝变异件（destroy 无条件 quit）FAIL×3＋Segmentation fault（rc139）。
- `build21m.log`／`build21c.log`＝变异构建与复原构建日志。

档位＝契约测试 exe 真机实跑＋变异必红；桌面级场景（关副窗→主窗可操作）未在本轮范围（见 #21 评论「剩余判据」）。
