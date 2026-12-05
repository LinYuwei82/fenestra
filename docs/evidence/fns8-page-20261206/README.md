# #8 页面级双窗订阅档证据（2026-12-06 凌晨）

issue #8 真机轮残项「页面级『只达目标窗』双窗页订阅档」的收口证据。
结论口径与判例见 `docs/catchup-window-system.md` §8；本目录只存原始证据，判读在 docs。

## 源码锚（本轮终版，三台字节相同）

同步基线＝前档（`fns8-real-20261205`）同一隔离法：`git archive HEAD` 打底＋仅本会话
改动文件覆盖（他会话在途 webview-PDF 未提交改动不入树）。本轮终版增量哈希：

| 文件 | sha256 |
| --- | --- |
| `examples/system_showcase/main.cpp`（分发器，四分文件） | `c3219ba92ada6e82089e70020a6bb133acc868f92df43d03d1bb66293db2ff89` |
| `examples/system_showcase/common.h`（采集页/看门狗/判据件） | `0bbf10f4b523cc86a0c142b8937d1c2a8b8a9af534d2629a3b1fbea7de97a70e` |
| `examples/system_showcase/modes_system.cpp` | `995732abbdd6a221079a37a63a645716c5b48f2e829e266b077470c643555b5a` |
| `examples/system_showcase/modes_window.cpp` | `615fbca0842adfc4cc5618ae1e016e89973f43e264402e0a91642a1b3c87fb47` |
| `examples/system_showcase/modes_forward.cpp`（instance-page＋就绪门＋探针） | `7cea3981b4bd2e65c7a8efda0773a17790b4361736508e97918bb5c24af66b73` |
| `include/fns/kernel/runtime.h`（`active_window_index()` 只读观测点） | `5e6f6a146ca6ff89a18a396eeb20d9a5d492d3e63ba1e4791de2deae1cef0088` |
| `src/kernel/runtime.cpp`（访问器实现，零行为变更） | `f49edab7b9b4bf8163b076b48154c3f5c4ccc5e70e2c7534a9ceb783ee04422f` |
| `tests/event_forwarding_test.cpp`（观测点三点锚） | `d1d33da965d7c9d0698caee3330644f9180558f318be2bb45872df645147ad75` |

Win/Debian 侧 `certutil`/`sha256sum` 与本机 `shasum` 逐字节对上（`7cea3981…` 等）。

## 三台环境与跑法

| 目录 | 机器 | 跑法 |
| --- | --- | --- |
| `mac/` | 本机 macOS 15.8.3/arm64 | `build-wp45` 直接跑，`--selfexec ./build-wp45/system_showcase` |
| `win200/` | `192.168.2.200`（Win 10.0.26300.9974） | console 会话 1：`schtasks /SC ONCE`（ST 07:00/07:30 不可达段）＋`/Run` 手触，外层 `ipwrap{a,b}.cmd`→`iprun{a,b}.cmd`（CRLF/纯 ASCII）；驱动 `--selfexec "%EXE%"` |
| `debian13/` | `192.168.50.130` | `xvfb-run -a`＋`WEBKIT_DISABLE_COMPOSITING_MODE=1`，`--selfexec ./build/system_showcase` |

## 判据链（每轮逐字）

`CLAIM state=1 → FOCUS request=.. ok=1 active=.. → PAGESREADY w0=1 w1=1 →
CLAIM state=2（子进程 Secondary，stdout 并入）→ FORWARDED payload=[..] → TRIGGER rc=0 →
PAGE index=0/1（目标页 `instance.forwarded=[..]`＋`deep_link.opened=..` 恰各一，
另一页 `sc:[]`）→ DIRECT/PROBE（下行回环 `probe=not_found` 与成熟窗直投 `probe.direct="d"`）→
VERDICT only_target=1 target_hits=1 other_hits=0 → EXITED`

- A 轮＝`--focus 1`，payload `fenestra://page/only`；B 轮＝`--focus 0`，
  payload `fenestra://page/left`。六轮全绿：
  `mac/round-a-focus1.log`、`mac/round-b-focus0.log`、
  `win200/ipa1.out`、`win200/ipb1.out`、
  `debian13/round-a-focus1.log`、`debian13/round-b-focus0.log`。
- 契约测试双机绿：`mac/event-forwarding-ctest.log`（ctest #43 Passed）、
  `win200/event-forwarding-eft.out`（MSVC 直跑 ALL PASS，原件自 `D:\fns8ip\eft.out`）。
- `win200/ipa1.jsonl`／`ipb1.jsonl`＝框架 JSONL 原件（stderr）。
- `win200/iprun{a,b}.log`＝外层包装回显。

## 分诊原件（Win200 首红＝测设时序竞速的判别链）

`triage-1-page-bundle.log`（外触发无门轮：FORWARDED 绿、页帧空）、
`triage-1b-probe-bundle.log`（`boot=1,cw=1,sc=[]`＝排页脚本/通道对象缺位）、
`triage-2-direct.log`（成熟窗 DIRECT 直投到页、真实转发帧仍丢＝唯时序可解释）、
`triage-3-selfexec-rc1.log`（cmd.exe 串首剥引号 rc=1 判例）。
**注**：四件为会话内 ssh 回读逐字转写（远端原件已被终轮覆写），非机器直存原件；
终轮四件（`ipa1.out` 等）为机器原件。

`mac/triage-eval-wrapper-case.log`＝判例①的 mac 现场（多语句探针 `PROBE ok=0`
且 RECHECK 无 probe 条目→改单表达式后同位绿）。

## 契约注记（非产品红的依据）

- 转发帧早于页监听器装载即丢＝既有设计：`ExternalEventPending` 只保证「实时投递
  ＋入缓冲」，缓冲取走归应用（`include/fns/kernel/external_event.h:50-52`），
  无自动重放承诺。页面侧「就绪后补取」留 mdpad 接线轮按需用 `take_pending_*`。
- `Runtime::deliver_topic_to_window` 本身无就绪门（`src/kernel/instance_runtime.cpp:191-197`，
  桥在 `attach_webview` 同步建好）；丢帧点在
  `Win32WebView::post_text` 未就绪静默返回（`src/platform/windows/win32_webview.cpp:122-126`）
  ＝三平台一致现状（mac/Linux 窗口极小），本页档未触达；如需就绪前缓冲属新契约，另行裁决。
