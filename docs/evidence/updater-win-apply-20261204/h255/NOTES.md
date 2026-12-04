# fenestra#17 WP4 — H255 Windows 真机轮证据（2026-12-04）

环境：Win11 `192.168.2.125`（ssh `lin`，会话 0，无 GUI 依赖）。
构建：`D:\wp4\src\fenestra`＝main `10328a3`（tar 整仓同步）＋`D:\wp4\src\kit`（本目录 harness.cpp/app.cpp/app.rc.in/CMakeLists.txt，仅测试物料不入正式库）。VS2022 Community 14.44 + Ninja + CMake 4.5，Release。
安装包：官方 NSIS 3.11 portable（tauri-apps/binary-releases 的 `makensis.exe`，H255 本机编译 `.nsi`＝本目录三份）。载荷 exe 带 `VS_VERSION_INFO`（app.rc.in：FILEVERSION 0,3,1,0 / 0,3,2,0），装后校验走 **默认 `VerQueryValueW` 探针（未注入桩）**。
清单：本机（159 Mac mini）`fns-sign` 用正式私钥签（公钥 `2db225c9…`＝`release_key.h` 烤进值），本地 `python -m http.server 8901 -d D:\wp4\serve` 投喂；payload-*.json 为本目录明文。

包哈希（sha256 / 字节）：
- wp4-app-0.3.2-win.exe `a1027d27986b8d59…` 47947（全装，好包）
- wp4-half-0.3.5-win.exe `06f0680dc60e58b1…` 39205（半装：rc=0 不落地 app.exe）
- wp4-oldver-0.3.6-win.exe `67c5096eb285e554…` 47720（装成旧版 0.3.1 载荷）
- wp4-mac-0.3.7.zip `1e8db78196b277e9…` 1427（mac 假包投喂诱饵）

## 判据与结果

### ① 真实 NSIS 包全链 update_check→download→apply→relaunch 版本翻正＋安装器记录核对 —— 通过
S1（`run/S1.log`，18:13 复跑轮）：check ok 0.3.2/seq1 → download ok（sha/size 校验）→ apply ok（M-A~M-E 默认探针全过）。
在场锁验证：旧 `app.exe --resident`（pid 12820，`run/resident.json`）运行中安装，`run/install.log` 记录 rename 原位覆盖手法（live→.old→删）。
relaunch：beacon `run/S1-beacon.json`＝新进程 pid 9232＋argv 携带（`arg1` 回显），安装目录 FileVersion=**0.3.2**；HKCU Uninstall 记录 DisplayVersion=0.3.2/InstallLocation（场景控制台输出）。
（同轮 18:11 首跑 pid 3536→22268 亦全绿，beacon 修复前后两跑互证。）

### ② mac zip 投喂不得假成功 —— 通过
S5（`run/S5.log`）：check/download 正常（zip 过 sha 校验），apply 确定性拒绝 **`NotExecutable`**（diag 明示「误把 zip 等非 .exe 包」）；beacon MISSING＝不进 relaunch；在场 FileVersion 保持 0.3.1（不让位）；harness exit 12 进程存活明示失败。

### ③ 半装失败校验不过→不让位明示失败可重试 —— 通过
S3（`run/S3.log`）：半装包 rc=0 → **`ApplyVerifyFailed`**（diag「检查是否实际落盘…可重跑安装」），beacon MISSING，旧进程继续。
S3r（`run/S3r.log`）：**同一 state 游标**下换 manifest-retry（seq2 好包）重试 → 全链成功，FileVersion=0.3.2，beacon pid 2204——失败不污染、幂等重试成立。
S4（`run/S4.log`）：oldver 包落地但 FileVersion 0.3.1≠期望 0.3.6 → M-E `ApplyVerifyFailed`，在场版本保持 0.3.1——「装了但没装对」同样被闸。

## 本轮暴露的正式链路缺口（未修，另行裁定）
1. **mdpad Windows 构建无版本资源**（仓内无 `.rc`，`CMakeLists.txt` 亦不生成）：默认 `VerQueryValueW` 探针在真 mdpad 包上必「读不到」→ Windows 自动更新成功路径**结构上不可达**。本 harness 轮用带 .rc 的替身 app 绕过；正式修复应入 #20（发布域）或 mdpad 侧独立笔。
2. mdpad **应用级 GUI（确认对话框）真机未跑**：H255 console 会话属 `si_men`，ssh 为 `lin`（会话 0），驱动前提不成立；本轮判据按框架级全链达成。真人/信标方案留待下轮裁定。
3. NSIS 获取路径备查：sourceforge 镜像与 nuget 在 H255 均不可达，mac brew `makensis` 3.13 bottle 运行时 `bad_alloc` 崩溃（h1/h2/h3 三试皆崩）；tauri `nsis-3.11.zip`（Windows portable makensis.exe）scp 上机可用。

## 机器残留（2026-12-04 收轮清理，用户词）
- `D:\wp4\` 已整树删除（`if exist` 判 WP4_GONE 实测）。
- 计划任务 `wp4srv` 已删（schtasks 成功回执）。
- 8901 `http.server` 随 ssh 会话 10 分钟超时已自动终止（2026-12-04 收轮实测），无残留。
