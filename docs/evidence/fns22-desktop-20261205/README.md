# fenestra#22 桌面档红绿配对（Win200 真机，2026-12-05）

issue 判据＝「Win200 真机：race/noclose 两模式 actor 线程 quit 均自然退出（exit
code 0，无外部 kill）」；本档补齐 #21/#22 轮遗留的桌面级验收（旧 fns18 run8 的
`DONE8` 系驱动 taskkill 兜底输出，不作数）。

## 机器与代次

- 机器＝Win200（`pc@192.168.2.200`，console user pc，session 1；投递＝
  `schtasks /Create /SC ONCE /ST 23:59 /RL HIGHEST /F`＋`/Run`，任务同步执行
  exe＝Task Scheduler 本身作看门狗与退出码收集器）。
- 绿＝`D:\fns23`（fenestra main 工作树 @`0705514`，含 #22 修复 `5385ddd`）。
- 红锚＝`D:\fns22old`（robocopy 同树＋`src/platform/windows/win32_platform.cpp`
  覆盖为修复前 `7e4f213` 版＝裸 `PostQuitMessage(0)`；PS Select-String 实证
  `quit_requested_`=0／裸 quit 行=1）。
- 构建＝`wp22/CMakeLists.txt` `add_subdirectory(WP22_SRC)`＋链接
  `fns_kernel fns_platform`＋拷 WebView2Loader.dll；Release。

## 测试件

`wp22_main.cpp`＝fns18 复现件简化派生（无 flag 文件、无 taskkill 兜底）：

- race＝两 worker 线程并发 `about.open`（非 UI 直调，worker 存活到 quit 之后），
  dump 后 actor 线程 `runtime.quit()`；
- noclose＝单 about 窗常驻（不关闭），actor 线程 `runtime.quit()`；
- 哨兵＝`QUIT-BEGIN / QUIT-CALLED / ACTOR-DONE / RUN-RETURN rc= / F22-WP end rc=`。

## 判据表

| 档位 | 文件 | 关键行 | 进程结局 |
|---|---|---|---|
| 绿 race | `green-race.log` | P1-race-two-open `window_count=2`（主+单扇 about）→ QUIT-CALLED → **RUN-RETURN rc=0 → F22-WP end rc=0** | LastTaskResult=0，自然退出，零 kill |
| 绿 noclose | `green-noclose.log` | P1-single-open 单扇 → QUIT-CALLED → **RUN-RETURN rc=0 → F22-WP end rc=0** | LastTaskResult=0，自然退出，零 kill |
| 红 race | `red-race.log` | QUIT-BEGIN/QUIT-CALLED/ACTOR-DONE 齐，**无 RUN-RETURN**（挂 3.5min+，二次 65s 复测不自愈） | 存活证实（Get-Process），判后 `schtasks /End` 善终 |
| 红 noclose | `red-noclose.log` | 同上形态，**无 RUN-RETURN** | 同上 |

红绿差异唯一变量＝`win32_platform.cpp` quit 实现（修复＝`5385ddd` post 转发＋
`quit_requested_` 置旗）⇒ 桌面档「非 UI 线程 quit → UI 循环自然退出」修复有效、
旧缺陷可复现，配对成立。

## 过程坑（驱动手法勘正，留后续取证复用）

1. PS `Start-Process -PassThru`＋内联 `WaitForExit`/轮询在 schtasks HIGHEST 会话
   不可靠（红轮 watchdog 卡死、判据行被 exe 持有的重定向文件锁吞掉）——正解＝
   **任务同步跑 exe**（`cmd /c start.cmd` 内直调＋`>` 重定向），判据＝主日志哨兵
   行＋`(Get-ScheduledTaskInfo).LastTaskResult`＋`Get-Process` 存活三重。
2. 该机 Task Scheduler 队列延迟 30–240s（run 派发≠起跑）；勿在等待窗内加发
   同任务＝多实例互踩（单实例转发＋WebView2 UDF 争用），一轮一投、按文件时间戳
   定归属。
3. ssh（中权限）杀不掉 HIGHEST 任务起的进程＝access denied 族，清理须走
   `schtasks /End`（杀任务进程树）或 HIGHEST 一次性 kill 任务。
4. `wp22.ps1`（v3 watchdog）留档仅作失败手法参考，本档判据不依赖其输出。

## 现场清理

四档收齐后 `schtasks` 枚举 fns22* 零残留＋wp22_main.exe 进程零残留（实测）。
msedgewebview2 孤儿群未清（该机 Qoder CN 本体亦 WebView2，逐杀有误伤风险）。
`D:\fns23`／`D:\fns22old` 目录保留至 #22 关账，清理等词。
