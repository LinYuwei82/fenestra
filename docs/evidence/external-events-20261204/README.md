# external-events Phase A 三平台真机验证证据（issue #6，2026-12-04）

基线：fenestra main `7a619c8` + Phase A 工作树（未提交）。载体 `ee_harness` 不入库，源码存
`harness/`（main.cpp / CMakeLists.txt / round_win.ps1）。JSONL 每行
`{t,pid,topic,payload}`，`artifact.*` 为诊断项，判据主题为 `deep_link.opened` /
`file.opened` / `instance.forwarded` / `pending.*`，均要求"恰一次 + 定向"。
Windows/Linux 上 `artifact.deep_link_events=file_open_events:not_supported_or_failed`
属设计边界（§6 矩阵），非失败。

## 判据结果

### macOS（本机，裸二进制 + `~/Applications/EEHarness.app` 捆绑包，ad-hoc 签名）

| 场景 | 文件 | 结果 |
| --- | --- | --- |
| M1 冷启动带 URL+文档参数（classify） | mac/r1.jsonl | dl=1；fo 双份均为 AppKit 对 argv 逐项合成 openFile 的原生行为（gate 后 classify 不再重复发布） |
| M2 冷启动 + pending 重放 | mac/r2.jsonl | pending.deep_link 恰一次，与实时帧同载荷 |
| M3 二次实例混合批转发 | mac/r3p/r3s.jsonl | 主实例 fwd/dl/fo 各恰一次；二次实例记录 `instance_state=secondary` 后 rc=0 即退（不双开） |
| M4 运行期 odoc（open -a 已运行实例） | mac/r4.jsonl | fo 恰一次（另含转发批 fo，两条链路各一事件流） |
| M5/M6 捆绑主实例 + 运行期 URL + 运行期文档 | mac/m56.jsonl | 原生 kAEGetURL dl=1、原生 odoc fo=1，procs 恒 1 |
| M7 LaunchServices 冷启动 URL | mac/m7url.jsonl | LS 拉起捆绑主实例，dl 恰一次，页面超时自退 procs=0 |
| M7 LaunchServices 冷启动文档 | mac/m7doc.jsonl | fo 恰一次（odoc 早投递 → 主实例），不双开 |
| M8 注册表派生扩展名 + 转发批 classify | mac/r8p/r8s.jsonl | association=planned；fwd/dl/fo 各恰一次；r8p 的 `file.opened ["16000"]` 即 AppKit argv→openFile 合成污染的实证（见"观察项"） |

本机回归：ctest 73/73（含 event_forwarding/file_association 新场景）+ ASan/TSan 并发用例零报告（§12 表）。

### Windows（H255 真机 pc@192.168.2.200，schtasks 交互桌面会话）

自动套件：`win/win-test.log` 67/67 通过（#18 event_forwarding、#50 file_association；
无头会话 e2e 走 77 跳过约定）。构建/配置：`win/win-cfg.log`、`win/win-build.log`。

桌面真机轮 `win/round.log` + `win/w1..w5.jsonl`：

| 场景 | 判据 | 结果 |
| --- | --- | --- |
| W1 冷启动 argv classify（URL+文档） | dl=1 fo=1 fwd=0 | PASS（w1.jsonl） |
| W2 主实例 + 二次实例混合批 | fwd=1 dl=1 fo=1，procs=1，二次记 secondary 即退 | PASS（w2p/w2s.jsonl，双击不双开·进程侧） |
| W3 框架 `--apply-association` 真实注册 HKCU .fnsa 后 `start` 打开文档（双击等价） | assoc=yes；主实例 fwd=1 fo=1，procs=1 | PASS（w3.jsonl，含 artifact.association=applied） |
| W4 `reg add` 协议 + `Start-Process fenestra-ee://…` URL | 主实例 fwd=1 dl=1（URL 经 shell 归一为 `fenestra-ee://win/?url=9`），procs=1 | PASS（w4.jsonl） |
| 收尾 `--unregister-association` + 协议删除 | unregister=ok、assoc_left=no、procs=0 | PASS（w5.jsonl） |

### Debian13 真机（lin@192.168.50.130，xvfb + dbus-run-session）

自动套件：`deb/ee-test.log` 64/64 通过。真机三路径 `deb/d*.jsonl`：

| 场景 | 结果 |
| --- | --- |
| D1 带参冷启动 classify | dl=1 fo=1 fwd=0（d1.jsonl） |
| D2 主/二次混合批转发 | fwd/dl/fo 各恰一次，secondary 即退（d2p/d2s.jsonl） |
| D3d 真实 MIME 关联（`gio open`，~/.local/share/mime 定义 + mimeapps.list） | 关联拉起二次实例 → 转发 → classify → fo=1 fwd=1，procs=1（d3d.jsonl；d3b/d3c/probe 为 xdg-open 缺失与回退 xterm 的排查记录） |

## 载体观察项（非 Phase A 缺陷，已/应回写文档）

1. **macOS AppKit argv→openFile 合成**：捆绑应用被 LaunchServices/终端带参启动时，AppKit
   会把每个 argv 项（含 URL、旗标值如 `16000`）合成 `application:openFile:`，与 StartupArgs
   classify 构成双份投递。Phase A 已在 `publish_startup_external_events()` 加 `__APPLE__`
   FileOpen 闸门（冷启动文档以 odoc 原生链路为准，§5 现状保留）；残余是原生链路自身会把
   非文件参数投进 `file.opened`（r1/r8p 可见），后续可评估 native 路径存在性过滤。
2. **事件回调内 quit 禁忌**：macOS 在 EventBus 回调（publish 栈内）直接 `runtime.quit()` 触发
   AppKit run 期断言 → terminate；载体改用页面定时调主线程命令退出（ipc_smoke 同款模式）。
3. **PS5.1 脚本编码坑（两轮假阴性根因）**：无 BOM UTF-8 中文注释被按 ANSI(GBK) 解码，吞行
   破坏后续语句，`Start-Process`/变量赋值静默劣化（计数全 0 无报错）。真机轮脚本必须纯 ASCII
   或带 BOM；本目录 `harness/round_win.ps1` 即修正后的 ASCII 版。

## 复现

- Windows：`schtasks /Create /TN fns-ee-round /TR "powershell -NoProfile -ExecutionPolicy Bypass -File D:\Projects\ee-harness\round_win.ps1" /SC ONCE /ST 23:59 /IT /F` 后 `/Run`（须已登录 console 会话）。
- macOS：`cmake -S harness -B build -DFENESTRA_ROOT=<fenestra>`；捆绑包 Info.plist 声明 `CFBundleURLTypes=fenestra-ee`、`CFDocumentTypes=.fnsa`，`lsregister -f` 后用 `open -a EEHarness.app` / `open <url>` / `open <file>` 触发。
- Debian：Release 构建 + `xvfb-run`；MIME 侧需 `~/.local/share/mime/packages/application-x-fnsa.xml` + `update-mime-database` + `mimeapps.list`，用 `gio open` 触发。
