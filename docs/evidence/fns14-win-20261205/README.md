# fenestra #14 站点外壳 Windows 面证据（Win200，2026-12-05 深夜）

外壳仓＝`site` 分支 `fenestra-desktop`。本轮构建的源码均为 `git archive` 出的干净树，未使用
任何在途工作树：

| 项 | 值 |
| --- | --- |
| fenestra | `2754735cadaf12bbc132f30e4ca3b38302749239`（archive sha256 `8c6c494c920c1757a510267e057dacdcb97ac4a21c7d672c4aa762a2b2177825`） |
| site | `b14409510485eaa87cc3ce7e0feda1afd25b6453`（archive sha256 `db2ea726e9f297856bc538b011c9f9e81c13f02cbc9fcf00de1c2917165f6a22`） |
| 构建树内 `desktop/src/main.cpp` | blob `219544afa0f9509e8b3dd42a90101653eb80c3ca`＝`b144095:desktop/src/main.cpp`（文件 sha256 `f5e8f32f8a21c0d068b82dbffaede6e824c3756ae81dfb6c8ebe80c5aafc0e0f`，与本机仓库文件同值） |
| 本机 | Win11 26300／WebView2 运行时 `158.0.4370.45`，console 会话 1（用户 `pc`） |
| 建树目录 | `D:\fns14\{fenestra,site}`（隔离，未碰 `D:\Projects\fenestra`） |
| 产物 exe | `D:\fns14\site\desktop\build\Release\xiaotu-site.exe`，注入桩撤掉还原重建后 sha256 `e39416e7c8c80c61def8e6072c1e023c376cd4845559b35fe90e900918d81674` |

结论正文（含跨档对齐表）已回写 site `desktop/README.md`（提交 `b2bc0ae`）。本目录只放原件。

## 四条判据

| 档 | 命令要点 | 结果 |
| --- | --- | --- |
| 金路 | `xiaotu-site.exe --selftest`，`FNS_PROBE_TIMEOUT_MS=300000` | exit **0**，`phases=4 rejected=0 timedOut=false unexpectedFailure=false notFoundNavFailed=false`，报告 5234 字节 → `win200-run3-gold-300s.*` |
| 注入非法消息 | 页内在真回执之后追加裸 JSON 与 `fns-probe:9:` 各一条（桩见 `win200-inject-stub-main.cpp`） | exit 仍 **0**、`phases` 仍 4、`rejected=6`；四条 `phase` 行＋`urlPolicy` 与金路逐位相同，报告内 `INJECTED` 命中 0 → `win200-run4-inject-300s.*` |
| 缺省预算（天然变异） | 同金路但不设 `FNS_PROBE_TIMEOUT_MS`（90s 整轮） | exit **2**、`ELAPSED_SEC=91`，`phases=3 timedOut=true`，部分报告落盘 4058 字节 → `win200-run5-default90s*`；另两次同参数复测分别停在 `phases=3`（4058 字节，`win200-run1-*`）与 `phases=2`（2780 字节，`win200-run2-*`）＝外链耗时抖动 |
| 服务会话直跑 | 同金路，但经 ssh（session 0） | exit **2**（`Start-Process -Wait -PassThru` 实测），`phases=0 rejected=0 timed_out=1 unexpected_failure=1`，`webview.controller_failed hr=-2147023496`（`0x80070578`），报告 382 字节 → 环境红，不入判据，仅记录会话约束 → `win200-run0-session0.*` |

`rejected=6` 而非 macOS 的 8＝第 4 相位注入的 2 条落在 `final→quit` 之后未投递（退出竞态），非守卫漏收。

## 三条环境定性

1. **zstd 档**：本机无 zstd。当前 HEAD 的 `fns embed` 缺省即 `--compress=zstd`，未链 zstd 时**直接报错退出**
   （不是旧 README 说的静默原样存储），`desktop/CMakeLists.txt` 的 embed 自定义命令因此整步 `MSB8066` 停建。
   本轮手跑 `fns embed <stage> <ASSETS_GEN> --compress=none` → `manifest: 0 zstd / 21 raw`
   （回执见 `win200-fns-embed-raw-tier.log`），再续建复用该产物。故 Windows 档＝raw，不可与 macOS 的
   `17 zstd / 4 raw` 横比。
2. **会话**：WebView2 只能在已登录的 console 会话创建，配方＝`schtasks /Create /SC ONCE /RL HIGHEST` ＋
   `/Run`，剧本内重定向输出；用完 `/Delete`（已删，避免 `/ST` 到点自启）。
3. **系统代理**：该机 `ProxyEnable=1`／`ProxyServer=127.0.0.1:10808`（监听者 PID 5680）。Chromium 吃系统代理、
   `curl` 不吃：`dl.xiaotu.online` 清单地址 `curl` 直连 `200 / 0.077s`，`curl -x http://127.0.0.1:10808`
   则 `schannel: failed to receive handshake`。因此四相位 `externalFetch`／`externalFetchNoCors` 全为
   `error: Failed to fetch`（`violations` 里没有 `connect-src` 记录＝非 CSP 拦），`d2e442e` 档的
   「Windows `no-cors`＝opaque」与 OSS CORS 的 Windows 面判定本轮**均不可复现**，属环境而非回归。
   本轮未改动该机任何代理/系统设置。

## 文件清单

- `win200-run0-session0.log`／`.report.json`／`-exit.txt`：ssh 服务会话（session 0）直跑档——日志经 cmd
  重定向所以是 UTF-8；证明「无桌面＝WebView2 控制器建不起来」，属环境红。
- `win200-run5-default90s.log`／`.report.json`／`-exit.txt`：缺省 90s 预算档的退出码原件（exit 2、91s）。
- `win200-run{1,3,4}-*.log`：控制台与内核诊断日志**原件**（PowerShell 5.1 `*>` 重定向＝UTF-16LE，未转码覆写）。
- `win200-run{1,3,4}-*.utf8.log`：同内容的 UTF-8 解码副本（`iconv -f UTF-16LE`），仅为便于检索。
- `win200-run{1,3,4}-*.report.json`／`win200-run2-default90s-phases2.report.json`：`--selftest` 报告原件。
- `win200-run4-exit.txt`：注入档的退出码与耗时（`EXITCODE=0 ELAPSED_SEC=121 TIMEOUT_MS=300000`）。
- `win200-inject-stub-main.cpp`：注入变异用的临时桩（相对 `b144095` 只在 `kDiagnosticsTemplate` 末尾加两条
  `chrome.webview.postMessage`），跑完已还原，构建树内文件 sha 已复核回 `f5e8f32f…`。
- `macos-gold-488eade.report.json`：跨档对照原件（macOS 金路 5154 字节，钉 fenestra `488eade…`）。

## 未覆盖

- `--click-probe` 真鼠标轮（需真人到场点击，本轮未执行）。
- x11／GTK 分支真机轮。

## 原件 sha256（本轮快照，21 件）

```text
96cc106c97e9a8eb…  macos-gold-488eade.report.json
2d5d7e41ce3cc14f…  win200-fns-embed-raw-tier.log
b2933f2957c2ccbd…  win200-inject-stub-main.cpp
936f8a74fb32b8cb…  win200-run0-session0-exit.txt
642ecda16791ec36…  win200-run0-session0.log
40493c49abdac640…  win200-run0-session0.report.json
6e3ca1531df84bbb…  win200-run1-default90s-phases3.log
bb786c01cdcaaa98…  win200-run1-default90s-phases3.report.json
373bfa5c418166d6…  win200-run1-default90s-phases3.utf8.log
fe544b3870a35776…  win200-run2-default90s-phases2.report.json
bb83e4633cf45bcd…  win200-run3-gold-300s.log
c2c18d20e6579317…  win200-run3-gold-300s.report.json
e7d5b63eb9d7f896…  win200-run3-gold-300s.utf8.log
e7d26a2c89630325…  win200-run4-exit.txt
481bd906c7f80c8b…  win200-run4-inject-300s.log
152afbc406b1596d…  win200-run4-inject-300s.report.json
0a02e83cea0a945c…  win200-run4-inject-300s.utf8.log
bde10c2f0a8dba62…  win200-run5-default90s-exit.txt
1f42bf464d5ae732…  win200-run5-default90s.log
33fea65c3ae2f52e…  win200-run5-default90s.report.json
32d4f5c39f799c80…  win200-run5-default90s.utf8.log
```
