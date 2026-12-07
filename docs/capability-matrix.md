# Fenestra 框架能力矩阵（2026-12-03 历史证据快照）

英文副本：[docs/en/capability-matrix.md](en/capability-matrix.md)（不新增能力声明，状态口径回指本页同一行与既有证据档）。

--8<-- "_shared/snippets/capability-matrix/source-of-truth.txt"

> **快照声明（2026-12-03 复核）**：本文原始调查针对 `fenestra@9d88cb5` 及当时三个外部应用的
> 提交/工作树，记录的是**那个时间点**的使用与验证状态，不是实时能力清单，也不应据文中的
> 「未提交」「未跟踪」判断当前 Fenestra 主干。下文保留原始证据与行号，不代表这些外部应用
> 现在仍保持相同状态。当前框架 API 以 [api.md](api.md) 和源码为准。
>
> **Fenestra 侧后续状态更新**：调查中标为「仅工作树」的关于页与 `fs.stat` /
> `fs.write_atomic` 已进入 `main`：关于页基础能力提交 `85e0838`、四层扩展 `e7089a7`，
> `fs.stat` / `fs.write_atomic` 提交 `95ca0c1`。因此这些条目当前应理解为「已在框架主干，
> 但原始调查时没有应用调用或真机验收证据」；这不等于外部应用已经完成接线或通过真机验证。
>
> **WP5（issue #7）后续补充**：框架新增对话框逐文件临时放行（`fns/kernel/fs_scope.h` 的
> `FsTemporaryScope`，`Runtime::fs_temporary_scope()` 登记确认路径，`FsOptions::temporary_scope`
> 消费）与 `[permissions]` 声明式接线（`apply_permission_options`，解析期能力名校验带行号）。
> 动词级 capability（`fs.read` / `fs.write` / `fs.write_atomic` / `fs.stat` / `fs.list` 同名分立）
> 自命令集落地起即存在，本次补上配置侧闭环。详见 [api.md](api.md) 对应小节；应用侧接线状态
> 以下方各应用仓库的提交为准，本快照表格不回填。
>
> **#19（2026-12-04）后续补充**：框架写侧守卫与读侧基线进入 `main`（提交 `19976c6`，设计稿
> `docs/fs-write-guard.md`）：`fs.read` 回传 `mtime`；`fs.write` / `fs.write_atomic` 支持
> `if_exists` / `expect_mtime` / `expect_size` 守卫字段，冲突回独立错误码 `conflict`；
> 不带守卫字段行为不变。下方「`fs.write_atomic` 无任何应用使用，也无真机验证」一行维持
> 原始快照口径，mdpad 接线与真机验收随 #19 WP3 另行回填。
>
> **#9（2026-12-05）后续补充**：命令面 WP1–WP4 的三平台真机档已落 §3.16/§3.17——
> macOS＋Debian13 真机全量绿、Win200 relay 真机判据组绿；两处红均在测试/工具侧并已根修
> （`leak_probe cmds` payload 模板字面段 `72fafd3`；`fns build` 资源打包 UTF-8→宽字符路径
> `601ef4d`）。Windows 侧该修复以 CI windows job 回归为收账判据，未收账前勿按「Windows
> 全档绿」引用。
>
> 原始写作范围：`/Users/lin/Projects/fenestra` 的框架能力，对照三个真实应用
> `xiaotu-inventory`、`mdpad`、`mote`。
>
> 本文只回答两个问题：**在原始调查时点，这个应用有没有真的在用 Fenestra 的这项能力**，
> 以及**证据在哪**。没有找到证据的格子写「未验证」或「未能确认」，不做推测补齐。

## 0. 先给结论式事实

| 仓库 | 原始 HEAD | 原始工作树状态（历史记录，非当前状态） |
| --- | --- | --- |
| `fenestra` | `973bc80` | 本文涉及的能力均已提交；核对时另有与本报告无关的并行未提交改动，不纳入结论 |
| `mdpad` | `b484a65` | 有未提交改动：接入框架 `about`（主程序、前端、索引页） |
| `mote` | `8bdb7e7` | 有未提交改动：Fenestra 外壳的 `fns_updater` 桥接（5 个未跟踪文件 + 7 个 `M` 文件，含 `modules/update-fenestra/`、`native/tests/update_fenestra_tests.cpp`） |
| `xiaotu-inventory` | `82fa078` | 干净 |

> 说明：下表把「提交证据」与「写作时工作树证据」分开标注。工作树可能在写作期间被并行
> 修改；凡标注「工作树」的结论都不应被当成已提交事实。

**最重要的一条前置事实：`xiaotu-inventory` 不是 Fenestra 应用。**
对全仓执行 `grep -ri "fenestra"`（排除 `.git`）为 0 命中；根 `CMakeLists.txt` 没有
`FENESTRA_ROOT` / `add_subdirectory`；桌面壳是自研的 WebView2 / WKWebView 外壳
（`shell/win/main.cpp`、`shell/mac/webview.mm`）。因此下表中 xiaotu 的框架能力一律是
「未用」——这不是「用了但没验证」，而是它根本不消费这套框架。它有同名的自研实现，
这反而构成了后文「重复实现」结论的一部分。

`mote` 也需要区分两层：

- **默认发布壳**：`shell/win/`（Win32 + WebView2）与 `shell/mac/`（AppKit + WKWebView）。
  `native/CMakeLists.txt:20` 的 `MOTE_FENESTRA_SHELL` 默认 `OFF`；`docs/技术方案.md`
  的总览图也只列这两套壳。
- **Fenestra 外壳**：`shell/fenestra_win/`、`shell/fenestra_mac/`，是 Step 1/2 的可选
  target，有独立打包脚本（`tools/package/package_fenestra_macos.sh`、
  `tools/package/package_windows.ps1` 的 `MoteFenestraWin.exe`）。
  只有这一层才可能算「在用 Fenestra」。本文把它标注为「仅 Fenestra 外壳」。

## 1. 状态口径

- **在用**：应用代码真实调用框架 API，且能在提交或可运行产物中找到接线。
- **部分用**：只用了子集，或只存在于可选外壳 / 未提交工作树。
- **未用**：全仓找不到框架 API 调用；或该应用不是 Fenestra 应用。
- **未验证**：有实现/接线，但找不到真机验收记录（单元测试、e2e 不算真机验收）。
- **未能确认**：仓库内证据不足，既不能确认使用，也不能确认未使用。

真机验收证据只认三类：真机验收报告/清单、提交信息中明确写出的真机实测、应用文档中
带日期与结果的验收段落。

## 2. 总览矩阵

| 框架能力 | `xiaotu-inventory` | `mdpad` | `mote` |
| --- | --- | --- | --- |
| 文件对话框 | 未用（非 Fenestra） | **在用** | 未用（Fenestra 外壳也自研） |
| fs 读写与原子写 / `fs.stat` | 未用（非 Fenestra） | **部分用**（`read/write` 在用；`stat`/`write_atomic` 未用；`list` 被调用但未授权） | 未用（自研 `EditorController`） |
| 单实例锁与 argv 转发 | 未用（非 Fenestra） | **在用** | **部分用**（仅 Fenestra Windows 外壳；macOS 外壳未配置） |
| 拖放 | 未用 | 未用 | **部分用**（仅 Fenestra 外壳） |
| 托盘 | 未用 | 未用 | 未用 |
| 多窗口 | 未用 | 未用 | **部分用**（仅 Fenestra 外壳） |
| 更新（清单/验签/下载/应用） | 未用（非 Fenestra） | **在用**（macOS 端到端） | **部分用**（仅 Fenestra 外壳，且仅未提交工作树；默认发布壳自研） |
| 关于页 | 未用（非 Fenestra） | **部分用**（仅未提交工作树） | 未用（自研） |
| 诊断与日志 | 未用（非 Fenestra） | **在用**（日志 + 崩溃；诊断事件未消费） | **部分用**（仅崩溃配置；日志自研） |
| 菜单与命令表 | 未用（非 Fenestra） | **部分用**（命令表在用；菜单未主动用） | **部分用**（菜单在用；命令表自研） |
| 深链接 / 文件关联 | 未用 | **部分用**（文件关联/文件打开；深链接未用） | **部分用**（macOS 文件打开；Windows 关联自研） |
| 全局快捷键 | 未用 | 未用（框架侧 #8 WP1 新落地，接线未启动） | 未用 |
| 开机自启 | 未用 | 未用（框架侧 #8 WP2 新落地，接线未启动） | 未用 |

## 3. 逐项证据

### 3.1 文件对话框

**框架侧证据**：`include/fns/kernel/dialog.h`；`Runtime::show_file_dialog`
（`docs/api.md:101`）；测试 `tests/dialog_test.cpp`；提交 `9d4b5e5`（三平台实现）、
`4ef7388`（默认扩展名 + Windows 宽字符路径）。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 全仓无 Fenestra 引用；自研：Windows `shell/win/main.cpp`（`IFileDialog` / `IFileOpenDialog`），macOS `shell/mac/webview.mm:251`、`:360`、`:451`、`:731`（`NSOpenPanel` / `NSSavePanel`） |
| `mdpad` | 在用 | `src/commands.cpp:148-200` 统一经 `runtime.show_file_dialog` 弹框；`fs_pick_file` / `fs_save_as` / `fs_import_files` / `fs_export_file` 四类入口；Windows 三处修复 `343d5d9`；双平台人工检查点 PASS 记录在 `DOGFOODING.md`（提交 `5d973a7`） |
| `mote` | 未用 | 连 Fenestra 外壳也走自研：`shell/win/dialogs.cpp:57`（`MoteOpenMarkdownDialog`）、`:88`（`MoteSaveDialog`），`shell/mac/dialogs.mm:31`（`MoteSavePanel`）；Fenestra 外壳调用点 `shell/fenestra_win/mote_fenestra_win_shell.cpp:1561`、`shell/fenestra_mac/mote_fenestra_shell.mm:599` |

### 3.2 fs 读写与原子写 / `fs.stat`

**框架侧证据（原始调查时点）**：`include/fns/kernel/fs_commands.h` 与
`src/kernel/fs_commands.cpp` 的 `fs.read` / `fs.write` / `fs.list`；提交 `9dbe1e8`；
UTF-8 路径修复 `36a799e`、`712f42f`、`2249905`；测试 `tests/fs_commands_test.cpp`；
文档 `docs/api.md`。
**当时未提交、现已进入 main 的部分**：原始调查时 `fs.write_atomic` 与 `fs.stat` 只存在于
工作树；后续由 `95ca0c1`（`feat(fs): fs.stat 单路径状态查询与 fs.write_atomic 原子替换`）
提交。当前实现仍位于 `src/kernel/fs_commands.cpp`，具体行号会随后续修改漂移，应以函数名为准。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 非 Fenestra 应用；文件 IO 走自研服务端与壳侧 `native_io`（`shell/common/native_io_ipc.h`、`shell/win/main.cpp` 的 `native_io.submit`） |
| `mdpad` | 部分用 | 已提交：`src/main.cpp:109-110` 只授权 `fs.read` / `fs.write`；`frontend/src/main.ts:76` 调 `fs.write`、`:100` 调 `fs.read`。`fs.list` 在 `frontend/src/main.ts:239` 被调用，但 `src/main.cpp` 未授权 `fs.list`，实际走 `main.ts:253-256` 的拒绝回退，不能算有效使用。`fs.stat` / `fs.write_atomic` 无调用 |
| `mote` | 未用 | 连 Fenestra 外壳也不用框架 fs：`shell/fenestra_win/mote_fenestra_win_shell.cpp` 与 `shell/fenestra_mac/mote_fenestra_shell.mm` 均通过 `core/editor_controller` 自研读写，Windows 侧用 `setReadAccessRoot`（`shell/fenestra_win/mote_fenestra_win_shell.cpp:691-693`） |

**真机证据**：`fs.read` / `fs.write` 有 mdpad 的 Windows 真机证据（`DOGFOODING.md` #25，
提交 `764eca9` / `6679308`；中文路径双击打开全链路 PASS）。`fs.stat` 与
`fs.write_atomic` **无任何应用使用，也无真机验证**。

### 3.3 单实例锁与 argv 转发

**框架侧证据**：`include/fns/kernel/single_instance.h`；`RuntimeConfig::single_instance_id`
（`docs/api.md:56`、`:119`）；测试 `tests/single_instance_test.cpp`；提交 `a3012d1`、
`cc9a938`；CLOEXEC 修复 `3211c79`；UTF-8 argv helper `20d9193` / `534aa80`；Windows
真机验收报告 `docs/acceptance-windows-report.md` 的 TC-SI-01/02/03（构建 `568eafc`，
功能提交 `3fa6a95`）。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 自研：`shell/win/main.cpp:1844` `CreateMutexW`，已存在时 `activate_existing_instance()`；`shell/win/README.md`「单实例」条目 |
| `mdpad` | 在用 | `src/main.cpp:69` `config.single_instance_id = "online.xiaotu.mdpad"`；`src/main.cpp:127-130` Secondary 直接退出 0；真机闭环见 `DOGFOODING.md` #15/#16（提交 `5528c8c`、`188a8ef`），#25 再次验证转发链路 |
| `mote` | 部分用 | 仅 Fenestra Windows 外壳：`shell/fenestra_win/main.cpp:56` 设置 `single_instance_id`，`:72-73` 订阅 `instance.forwarded`；Fenestra macOS 外壳未设置 `single_instance_id`（`shell/fenestra_mac/main.mm:308-316`）。默认发布壳另有自研单实例转发（提交 `8c55319`、`91b0e3e`）；Fenestra 外壳的 Windows 转发**未见真机验收记录** |

### 3.4 拖放

**框架侧证据**：`WebView::set_file_drop_handler`（`docs/api.md:99`、`:167`、`:208`）；
测试 `tests/file_drop_test.cpp`、`tests/win32_file_drop_test.cpp`、
`tests/win32_file_drop_integration_test.cpp`（gui）；提交 `d3f715a`、`1a88933`。
`1a88933` 的提交信息包含 12600K + WebView2 真机坐标与拖放事件证据，是框架层真机验证。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | `shell/` 内无 `IDropTarget` / `WM_DROPFILES` / 拖放注册代码 |
| `mdpad` | 未用 | `src/`、`frontend/src/` 无 `set_file_drop_handler` / `file_drop` 调用 |
| `mote` | 部分用 | 仅 Fenestra 外壳：Windows `shell/fenestra_win/mote_fenestra_win_shell.cpp:884`、macOS `shell/fenestra_mac/mote_fenestra_shell.mm:276`；默认发布壳自研拖放（`shell/win/drop_target.cpp`、`shell/mac` 的 `NSDraggingDestination`）。Fenestra 外壳拖放无应用层独立验收记录（框架层真机证据见提交 `1a88933`） |

### 3.5 托盘

**框架侧证据**：`include/fns/kernel/tray.h`；`src/kernel/tray.cpp` 与三平台实现；
文档 `docs/api.md:93`、`:516`；提交 `cb644bb`、`62ff7a5`。
**测试**：`tests/system_ui_test.cpp:154` 起，但使用 `FakePlatform` 记录调用，不是真机。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 无 `TrayIcon` / `Shell_NotifyIcon` / `NSStatusItem` 引用 |
| `mdpad` | 未用 | 无托盘相关调用 |
| `mote` | 未用 | 无托盘相关调用（含 Fenestra 外壳） |

**判定**：框架有实现，测试仅假平台单测，**无真机验证，也无应用使用**。

### 3.6 多窗口

**框架侧证据**：`Runtime::create_window`（`docs/api.md:82`）；测试
`tests/runtime_test.cpp:168`、`:434`；e2e 样例 `examples/multi_window_smoke/main.cpp`，
注册为 `e2e_multi_window`（`CMakeLists.txt:1048`），提交 `0446b2d`。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 单窗口壳；`shell/` 无多窗口创建路径 |
| `mdpad` | 未用 | `src/main.cpp` 只建主窗口，无 `create_window` / `window_count` 调用 |
| `mote` | 部分用 | 仅 Fenestra 外壳：Windows `shell/fenestra_win/mote_fenestra_win_shell.cpp:1721`、macOS `shell/fenestra_mac/main.mm:185`；默认发布壳自研多窗口。Fenestra 外壳有 Windows 真机修复提交 `9253482`，但提交内容只覆盖菜单标签/连按快捷键/PDF 回调，**不构成多窗口专项真机验收** |

### 3.7 自动更新（清单 / 验签 / 下载 / 应用）

**框架侧证据**：`updater/include/fns/updater/*`；测试 `updater/tests/updater_test.cpp`、
`sign_test.cpp`、`keyring_test.cpp`、`apply_test.cpp`、`channel_test.cpp`、
`http_test.cpp`、`http_body_test.cpp`；e2e `examples/update_smoke`（`CMakeLists.txt:1069`）；
提交 `2d4dc65`、`20b8e1b`、`6fec351`、`4f935e8`；`README.zh-cn.md`「自动更新」章节
（`README.zh-cn.md:534-684`）。

> **2026-12-04 Phase B 补记（fenestra#6 §13/§14，工作树，未入提交）**：新增
> `relaunch(exe, argv)`（POSIX execv argv 往返=已自动验证 `apply_test::test_relaunch_argv`；
> Windows `CreateProcessW`+`ExitProcess` = 已自动验证 H255 `relaunch_win_test` ALL PASS：
> S1 不返回+argv、S2 让位后 Primary+argv、S3 holder 竞态 Secondary；
> `docs/evidence/relaunch-20261204/win/`）；`ApplyStrategy::pre_apply`
> 否决→`Cancelled`（已自动验证）；`SingleInstance::release()` / `Runtime::release_single_instance()`
> 让位 API（已自动验证 `single_instance_test`）；`deliver_topic_to_window` 提为公开。
> mdpad `update_apply` 迁移为显式策略 + pre_apply 保存回执编排 + 让位 relaunch，
> 旧 deprecated 站点摘除（`check_deprecated_apply.py` 双仓 0 站点）。真机端到端补记指针：mdpad
> macOS 应用级更新全链路仍待验证。

> **2026-12-07 v2 重建补记（WP-0～WP-6 已落本地，CI／真机未收）**：
> ① 本节上文（含 §3.7 原证据与下表行内的 `fns::updater` 引用）按 §末路径口径读作 **v1 归档**
> `updater-back/`＋`fns::updater_back`＋测试名 `_back` 后缀。**v2 新模块真源**＝
> `updater/include/fns/updater/*` + `updater/src/*.cpp` + `updater/tests/`，门
> `FENESTRA_ENABLE_UPDATER`（`CMakeLists.txt:380`），ctest 名 23 项（`error` / `version` /
> `channel` / `updater_options` / `http_iface` / `manifest` / `keyring` / `release_state` /
> `trust` / `download` / `download_verify` / `feed` / `pe_probe` / `nsis_verify` / `apply` /
> `events` / `install` / `service` / `service_policy` / `security_level` / `pkg_sign` /
> `cancel_event`）＋发布链 `release_chain_v2`。
> ② 本节已具备的账＝**本机面**：macOS 五态势（仅 v2 110 例／v2+SIGN 112 例／仅归档 99 例／三档全开
> 123 例／默认 OFF 88 例，WP-9 后重算）、ASan 22/22、变异锚逐档闭环（WP-5 §16／WP-6 §17／WP-9 §20）。
> ③ **真机面全未验**＝Windows（NSIS 静默装＋装后版本回读＋`RelaunchNow`）、macOS（`.app` 交换＋开机待装）、
> Debian13（AppImage 原地替换）三平台的 v2 全链均无实拍；`apply`／`install`／`service` 三格在本表按
> 「已自动验证，真机未验证」计，不得据本机绿升档。CI 定账同样未收。
> ④ e2e 面更正：`examples/update_smoke` 现注册于 `CMakeLists.txt:1597-1598` 且**仍链 `fns_updater_back`**，
> v2 尚无页面级 e2e 样例（迁移随 WP-8）。
> ⑤ 下游账：`mdpad`（上表）与 `mote` 工作树桥接调用的都是 v1 API（`check_now` / `download_now` /
> `apply_update(package, strategy)`），v2 迁移与清单资产名从 `manifest-<platform>.json` 改为单份
> `manifest-feed.json` 一并属 WP-8 范围；**`xiaotu-inventory` 不链接本仓更新器**（上表行内已列文件级
> 自研链证据），故 v2 的破坏性变更对它无影响——此条从推断改为已核对。

> **2026-12-07 复核（WP-9／WP-10 轮，覆写上表补记 ①②的行数与档位）**：
> ①′ v2 单测＝**24 项**（上列 22 项＋`electron_feed`／`electron_chain`），`add_test` 实测范围
> `CMakeLists.txt:426-576`，契约 `release_chain_v2` :610（块 :599-618）；模块门仍 :378。
> ②′ macOS 五态势（全新 `build-cnt10-*` 树重测）＝默认 OFF **88**／仅 v2 **112**／v2+SIGN **114**／
> 仅归档 **99**／三档全开 **125**；ASan 更新器子集 **24/24**（全量 ASan 唯一红＝窗口域已知档
> `cocoa_window_lifetime`）；变异锚逐档闭环（WP-5 §16／WP-6 §17／WP-9 §20／WP-10 §21）。
> ③′ 新增能力＝客户端可**直接读 electron-builder 的 `latest.yml`**（`make_electron_feed_source`，
> 适配层接在 `FeedSource` 缝上，信任序与 `updater.cpp` 零改动）；该通道只在 **Simple 档＋未登记公钥**
> 时有意义，且清单地址**无条件要求 HTTPS**。四条如实语义差照旧（stagingPercentage 忽略、releaseNotes
> 单行、预发布版本拒读、blockmap 不读）——真源 `docs/updater-v2-rebuild-plan.md` §21、
> `code-wiki/08-updater.md` §10。
> ④′ 上文 ③「真机面全未验」的判定**不变**：本轮全部证据仍是本机面（macOS ctest／ASan／变异），
> Windows 与 Debian13 的 v2 全链无实拍，CI 定账未收，不得据此升档。

> **2026-12-07 复核（WP-12 异步取包面轮，覆写 ①′／②′ 的用例数与档位）**：
> ①″ v2 单测＝**25 项**（＋`async_download`），`add_test` 现测范围 `CMakeLists.txt:430-580`（新用例登记块
> `:581-587`，`add_test(NAME async_download` ＝ `:587`），契约 `release_chain_v2` `:621`；模块门仍 `:380`
> （在位移起点之前）。锚点换算规则与逐格表见 `docs/updater-v2-rebuild-plan.md` §24：≤408 不动／409-578 **+2**／≥579 **+9**。
> ②″ macOS 五态势（各自全新 binaryDir 的 `ctest -N`，主线定账轮实测＝重建方案 §24.1）＝默认 OFF **88**／
> 仅 v2 **113**／v2+SIGN **115**／仅归档 **99**／三档全开 **126**＝**凡含 v2 的三档各 +1**，其余两档逐字不变；
> ASan 更新域子集 **11/11**（`build-wp12-asan`，`nm` 709 个 asan 符号＋`___asan_init` 未定义引用＝插桩真生效）；
> 变异锚三把闭环（削取消分路／削 `download.cpp:261` 停止位／断进度转发，红因逐条命中点名断言）。
> ③″ 新增能力＝**给 UI 线程之外取包的官方句柄**＝`async.h` 的 `download_update_async`／`AsyncDownload`
> （`valid`／`done`／`cancel`／可重复 `get`）。形态＝**薄封装**：起线程＋转 `std::stop_token`＋交付终态，
> 取包仍走同一个 `UpdateDownloader::download`，故取消／Range 续传／重试／摘要校验的语义与同步入口逐格相同
> （**取消只出 `update-cancelled`，不出 `error`**；句柄析构＝`request_stop`＋`join`）。mote 迁移的「缺异步」硬门
> 由此解除，调用点映射与两处真语义差（`dest` 参数消失／`max_attempts` 无对应格）见
> `code-wiki/08-updater.md` §3 与 `docs/updater-electron-comparison.md` §9 条 1 的 dated 处置。
> **dated 指针补正（2026-12-08 · 主线）**：上面这条指针半悬空＝`max_attempts` 的归属**不在** comparison §9 条 1
> （那条的 dated 处置只覆写「无异步下载面」这一格）。现读真源＝`docs/updater-v2-downstream-migration.md` §4 末段
> 「主线补裁（dated 2026-12-07 23:40）」＝**归下游映射格子，v2 不加可配旋钮**；对照载体格＝
> `docs/updater-electron-comparison.md` §6「重试上界」行。v2 并非「不管重试」＝`updater/src/download.cpp:24` 的
> `kMaxAttempts = 2` ＋首轮 `.partial` 续传（`:184`／`:188-189`／`:220-221`）：被去掉的是**可配性**，不是能力。
> 本条只补正指针，上文一字未改。
> **dated 指针补正第二处（2026-12-08 · 主线，同轮）**：上一段只补了 `max_attempts` 半边——`dest` 参数消失那格
> 同样**不在** `code-wiki/08-updater.md` §3（该节现测 12 行，「落点／目标路径／`download_now`」0 命中）。真源＝
> `docs/updater-v2-downstream-migration.md` §4 条 2（`download_now(info, dest)` → `download_update(info, platform,
> arch, …)`，落盘目录取 `config.h:52 download_dir`，返回值升格 `DownloadResult{path,bytes,digest}`）＋同稿 §2 表末
> 「—（下载落点）」格。
> ④″ **真机判定仍不变**：WP-12 的证据全在 macOS 本机面，Windows／Debian13 与 CI 面**未跑**（本笔禁区＝
> 不推送／不 dispatch／不发版）；`UpdaterService::tick()` 仍是同步入口，本笔没把服务层搬到异步。

> **dated 复核（2026-12-07 · WP-11 后；只覆写 ①′ 的行号，用例数与五态势不变）**：WP-11 往 `fns_cli`
> 源列表插了一行 `tools/cli/src/release_trust.cpp`（含注释＝`:100-101`），**其后所有 `CMakeLists.txt`
> 锚整体 +2**：模块门 :378→**:380**、v2 块 :379-580→**:381-581**、`add_test` 区间 :426-576→
> **:428-578**（`electron_feed` :570→**:572**／`electron_chain` :576→**:578**）、契约
> `release_chain_v2` :610→**:612**（块 :599-618→**:601-620**、缺 python3 的显式警告
> :600-604→**:602-606**、`if(TARGET fns-sign AND FNS_PYTHON3)` 注册门 :605→**:607**）、
> `target_link_libraries(fns_updater …)` :404→**:411**（Windows `version wintrust` **:415**、macOS
> `Security`／`CoreFoundation` **:418**）、`fns-sign` 独立门 **:586-597**、归档 `*_back` 块
> **:253-374**。块内 `add_test(NAME` 计数现测仍 **24**，故 ①′ 的「24 项」与 ②′ 的五态势
> **88／112／114／99／125** 照旧成立。另补一处**早于 WP-11 的既有漂移**：上文 ④ 的
> `examples/update_smoke` 三格锚现测＝门 `if(FENESTRA_ENABLE_UPDATER_BACK)` `:1638`／注册
> `:1639-1640`／e2e `fns_add_e2e_test(update_back …)` `:1732`（④ 原文 `:1597-1598` 是更旧树的数）。
> 逐条复核手法见 `code-wiki/08-updater.md` §11。另两处**下游/首页侧的旧数**同日重测：上文「自动更新」小节
> 引用的首页章节区间 `README.zh-cn.md:534-684` 现测＝**`:539-822`**（`## 自动更新（可选模块）` 起、
> `## 许可证` 前）；下方 `mdpad`／`mote` 两行的调用点锚属更旧树，本轮只读盘点重测后的现测值与
> v1→v2 迁移动词表见 `docs/evidence/updater-downstream-20261207/inventory.md`（含 mote 的 pin
> `a2aec74`＝早于 WP-0，仍在编 v1 树）。真机面与 CI 定账的判定**不变**。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 非 Fenestra 应用；自研更新链：`core/{include,src}/*update*`（`update.h` / `update_engine.*` / `update_signature.*`）、`shell/win/updater_win.cpp`、`shell/win/shell_relayup.cpp`、`shell/mac/updater.mm`（Sparkle），见 `README.md` 与 `shell/win/README.md`「自动更新桥」 |
| `mdpad` | 在用 | `src/commands.cpp:70-80` 构造 `fns::updater::Updater`；`update_check` / `update_apply`（`:95-124`）走 `check_now` → `download_now` → `apply_update` → `relaunch`；能力授权 `src/main.cpp:113-114`。真机端到端 0.1.0 → 0.2.0 PASS：`DOGFOODING.md` #18（提交 `9288702`）。注意：Windows 侧只实测了「检查更新」按钮（网络错误符合预期），`apply_update` 的真机证据在 macOS |
| `mote` | 部分用 | **HEAD（`8bdb7e7`）未接线**：默认发布壳与 Fenestra 外壳都走自研 `modules/update/` + `shell/win/updater_win.cpp` + `shell/mac/updater.mm`（Sparkle），HEAD 的 `shell/mac/updater.mm` 没有 `fns::updater` 引用。**工作树有未提交桥接**：新增 `modules/update-fenestra/`（未跟踪），`native/CMakeLists.txt` 为两个 Fenestra 外壳定义 `MOTE_FENESTRA_UPDATER=1` 并链接 `fns_updater`（`native/CMakeLists.txt` 工作树 diff），`shell/win/updater_win.cpp` 与 `shell/mac/updater.mm` 增加 `fns::updater` 分支：Windows 侧清单/下载/安装全走框架（`updater_win_fenestra_flow.inc:211` `download_async`、`:260` `apply_update` + `make_nsis_strategy`，绿色包用 `make_green_tree_strategy`），macOS 侧清单验签走 `fns::updater::Keyring`（`shell/mac/updater.mm` 工作树 diff），下载/安装仍走 Sparkle。另有未跟踪单测 `native/tests/update_fenestra_tests.cpp`。无提交、无真机记录 |

### 3.8 关于页

**框架侧证据**：`include/fns/kernel/about.h`、`src/kernel/about.cpp`、
`src/kernel/runtime_about.cpp`、`tests/about_test.cpp`、`docs/api.md:310` 起
（`about.info` / `about.open` / 默认页面 / 诊断复制）。
**状态（原始调查时点）**：以上文件当时全部为未跟踪或未提交（`git status`：
`?? include/fns/kernel/about.h`、`?? src/kernel/about.cpp`、`?? src/kernel/runtime_about.cpp`、
`?? tests/about_test.cpp`；`docs/api.md`、`CMakeLists.txt`、`README.md` 为 `M`）。
**当前框架状态：已进入 `main`**，基础实现提交 `85e0838`，四层扩展提交 `e7089a7`；
mdpad 等外部应用的接线状态未在本次复核中重新检查。

**Win 复用状态（2026-12-04，#18② 修复轮，fenestra 工作树未提交）**：Windows 上非 UI
线程发起的关于窗打开存在「两扇并存」竞态（复现与根因见 `docs/about-window-win-dual-dpi.md`）。
修复＝`CommandRegistry::invoke` 对 Main 命令统一 marshaling 回平台 UI 线程串行执行（不加锁），
复用判定与建窗线程限定天然收口；mac 契约测试 `tests/main_thread_dispatch_test.cpp`
（ctest 80/80＋变异必红）已固化。真机档位如实：Win/Debian 待 CI 编译；Win200 race 翻绿、
H255 100%/150% 两档复用恒单扇（客户区恒 560x680）未跑（WP3）。本段收口前，Windows 平台
关于窗「复用」不得写成已真机验收。

**WP3 复核（2026-12-04 深夜，`c7aadae` 已双推；本段 fenestra 工作树未提交，等词）**：
上一条「未跑」项已部分转正。① CI＝windows job Test 72/72＋Package build 84/84 全 Passed，
`main_thread_dispatch` 两栈均实际运行通过；unix（ubuntu-24.04＋macos-latest）/quality/docs
同绿＝Debian 侧仅 CI 编译＋契约档。② Win200 race 翻绿（run8，`c7aadae` 重编 exe）四项判据
全绿：并发双发仅单扇（window_count=2＝main+about，xprobe 外部枚举单扇关于窗）、日志唯一
`"index":1`、零 AV／零 controller_failed／零 `0x802A000C`、无死锁六段全 ok；红锚
`out-run7.log`（index=2＋`0x802A000C`×2）留存 `D:\fns18`。③ H255 100% 档复跑（fns18b8，
同源 exe 跨机直用）＝复用恒单扇（同 hwnd 贯穿 P1→P4）、客户区恒 560x680、外框 576x719／
DWM 562x712／CLAMP 探针读数与修复前基线逐项一致，无回归。**未跑档如实维持**：H255 150%
档（需真人经 UU 滑条改缩放）、Debian13 真机行为档。Windows 行为验收档＝两机真机（race
翻绿＋100% 复用复核），150% 档待补跑后方可写全。另记本账域外新发现：非 UI 线程
`Runtime::quit()` 对 win32 无效（`win32_platform.cpp:102` `PostQuitMessage(0)` 投递调用线程
队列，UI 循环收不到 WM_QUIT），归账待用户裁定，不在 #18 修复域内。

**WP3 150% 档复核（2026-12-05 午，H255 真人 UU 滑条轮；本段 fenestra 工作树未提交，等词）**：
上一条「未跑档」中的 H255 150% 档已翻「真机验证 PASS」。驱动＝`C:\fns18\h255run150.cmd`
经 `fns18g150` 计划任务（si_men console 会话 1、High IL）触发，跑修复代次
`fns18_repro.exe noclose`（12-04 23:30 `c7aadae` 重编）。跑前把机上修复前 150% 基线
`copy /Y` 留底为 `out-150.prefix.log`／`xprobe150.prefix.log`（driver del 同名件）。
`dpi=144` 下逐项对撞修复前基线（本地副本 `/tmp/fns18-h255g150/`＋`/tmp/fns18-repro/h255-*150-fixed.log`）：
串行双 invoke 恒单扇（关于窗唯一 hwnd，旧两扇不复现）、PM 观察者客户区**恒 560x680**、
外框 582x736／DWM 564x727、unaware PS 探针 388x491＝物理÷1.5、CLAMP `566x680@(1500,10)`
读回＝请求值（钳位否证在 150% 依旧成立）、屏幕 `1067x600`／工作区 `1067x552`——**尺寸三件套
逐位吻合＝无回归**。唯一差异＝`CW_USEDEFAULT` 级联起点（关于窗 38→76、主窗 114→152），
属系统级联步长随 DPI 放大（见 `docs/troubleshooting.md`「窗口读数与 DPI awareness」§3），
按设计稿验收口径属相对判据、非回归。销回 100% 后复测 si_men 注册表 `DpiValue=0x0`、
`LogPixels`/`Win8DpiScaling` 均无值＝干净态。**至此 #18 Windows 行为验收档＝两机 DPI 三档全齐**
（Win200 race 翻绿＋H255 100%＋H255 150%），唯 Debian13 真机行为档仍维持 CI 编译＋契约档
（x11 域外，本账不动）。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 自研「关于」：Windows `shell/win/main.cpp:1198` 关于框；macOS `shell/mac/webview.mm:978` 菜单项；另有应用内「关于与诊断」页 |
| `mdpad` | 部分用 | **仅未提交工作树**：`src/main.cpp:75-80` 注入 `config.about`，`:115-116` 授权 `about.info` / `about.open`；`frontend/src/main.ts:306-311` 的「关于」按钮调用 `about.open`；`frontend/index.html:16` 新增按钮。无提交、无真机验证记录 |
| `mote` | 未用 | 自研：Windows `shell/win/about_dialog.cpp`（Fenestra 外壳也复用它），macOS `shell/mac/about_window.mm`；Fenestra macOS 外壳未接线关于页 |

**判定（仅限原始调查时点）**：框架能力当时已在工作树实现且有单元测试；现在已进入主干。原始调查时**三个应用的发布版本都没有使用，也没有任何真机验证**；当前应用状态需重新核查，不能由本快照推断。

**末窗退出契约（2026-12-05，狗粮 #21 修复轮，fenestra 工作树未提交）**：修复前 win32/x11gtk
在任意框架顶层窗销毁时无条件请求退出主循环（win32 `WM_DESTROY`→`PostQuitMessage(0)`；
x11gtk destroy 信号→`gtk_main_quit()`），关闭副窗（如关于窗）即杀主循环＝主窗全冻；cocoa
早已是「末窗才退」基准。修复＝三后端统一 `set_exit_on_last_window_closed`（既有旋钮，默认 YES）
契约：win32 平台层存活窗集合（`live_windows_`＋destroy 回拨）、x11gtk `windows_` 空集判据、
cocoa 真窗枚举不动（见 `docs/window-lifetime-quit.md` §3.1）。**档位如实**：mac 回归 ctest 全量
绿（cocoa 未改动）；**Win200 真机**＝`win32_window_lifetime` Passed（真实窗＋消息循环，会话 0
直跑）＋变异件（回退无条件 PostQuitMessage）3 FAIL＝契约非真空；**Debian13 Xvfb 真机**＝
`gtk_platform_lifetime` ALL PASS＋变异件（destroy 无条件 quit）FAIL rc139；CI windows job
`win32_window_lifetime` #55 Passed＝CI 实跑。**机制翻案（勿再写错判据）**：`PostQuitMessage`
的 WM_QUIT 滞留队列直到排空，销毁后同栈嵌套 post 对旧缺陷不红——存活判据必须泵启动前销毁＋
跨线程延迟投递（设计稿真机轮勘正段）。行为翻正风险：依赖旧「关任意窗即退」的调用方须改显式
`quit()`；mdpad 接线复核结果见 DOGFOODING 台账（本段只记框架契约，应用侧不自证）。

**quit 线程限定契约（2026-12-05，狗粮 #22 修复轮，fenestra 工作树未提交）**：修复前非 UI 线程
`Platform::quit()` 在 win32 永挂 UI 循环（裸 `PostQuitMessage(0)` 投调用线程队列）、cocoa 装配期
（run 未起）直调 `quit()` 后 `[NSApp run]` 永挂（`stop:` 无持久状态，探针挂死实档）；x11gtk 本就
置旗基准。修复＝三后端统一契约（`platform.h` `quit()` 注释上提）：run 已起＝win32 经 post 通道
UI 线程执行 `PostQuitMessage`、cocoa 直投 stop+wake（跨线程实测受得住，无转发层）、x11gtk
`gtk_main_quit`；run 未起＝`quit_requested_` 置旗，随后的 `run()` 入口直返 0；fire-and-forget，
只停循环不销毁窗（与 #21 销毁语义正交）。**档位如实**：Win200 真机＝`win32_quit_threading`
Passed 0.52s＋变异件（回退裸 PostQuitMessage）Timeout 59.99s 判红；mac 真机（物理桌面）＝
`cocoa_quit_threading` 三场景 Passed 1.01s＋变异件（回退无置旗直投 stop）Timeout 判红；
Debian13＝x11 既有置旗形态未改码，行为档沿用 #21 轮 `gtk_platform_lifetime`；CI 自推送起。
证据＝`docs/evidence/fns22-20261205/`（win200 七件＋mac 六件，红绿同批配对）。见
`docs/window-lifetime-quit.md` §3.2/§7。

### 3.9 诊断与日志

**框架侧证据**：`include/fns/kernel/log.h`（滚动 JSONL）、`diagnostic.h`、`metrics.h`、
`crash.h`；测试 `tests/log_file_test.cpp`、`tests/observability_test.cpp`、
`tests/crash_test.cpp`；提交 `490146f`、`4c6278b`、`1668da8`、`2184c95`、`1a4e4e0`、
`31264ad`、`9d4b5e5`；Windows 真机验收报告 TC-CR-01/02（真实崩溃落盘 + 重启恢复）。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 自研日志 `shell/win/shell_log.cpp`（`shell-boot.log`，按大小轮转）；应用内诊断页见 `README.md` |
| `mdpad` | 在用 | `src/main.cpp:62` 安装 `install_file_log_sink`（`mdpad.log`）；`src/commands.cpp:193` 落对话框结果日志；崩溃处理器默认开启；真机依据 `DOGFOODING.md` #18（文件日志 sink）与 #22/#25（诊断文案）。**诊断事件主题（`navigation.intercepted` / `csp.violated` / `asset.miss`）未见前端订阅** |
| `mote` | 部分用 | 仅崩溃配置走框架：`shell/fenestra_win/main.cpp:58-59` 设置 `crash_app_id` / `crash_app_version`；日志自研 `shell/fenestra_win/mote_fenestra_win_shell.cpp:76` 的 `LogLine`（`OutputDebugStringW` + `MOTE_LOG` 文件）。默认发布壳同样自研日志 |

**真机证据**：崩溃报告与恢复有框架级 Windows 真机报告（`acceptance-windows-report.md`
TC-CR-01/02）；文件日志有 mdpad 真机使用记录。**诊断事件的前端消费没有应用使用，也没有真机验证**。

### 3.10 菜单与命令表

**框架侧证据**：`include/fns/kernel/menu.h`、`Runtime::set_menu_bar`
（`docs/api.md:105`）；命令表由 `fns gen bindings` 生成（`tools/cmdgen/`）；测试
`tests/standard_edit_menu_test.cpp`、`tests/cmdgen_test.cpp`、
`tests/generated_registry_test.cpp`；提交 `cb644bb`、`d3f715a`、`5175718`；
macOS 默认主菜单 `9d88cb5`。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 自研菜单：`shell/mac/webview.mm:972-1019`（`NSMenu` 应用/文件/编辑/窗口菜单）；命令通过服务端 HTTP/JSON，不走 `CommandRegistry` |
| `mdpad` | 部分用 | 命令表在用：`src/commands.h` + `generated/command_registry.gen.cpp` + `generated/bindings.gen.ts`；菜单未主动使用（`src/main.cpp` 无 `set_menu_bar`，依赖框架在空菜单时安装的 macOS 默认主菜单 `9d88cb5`） |
| `mote` | 部分用 | 仅 Fenestra 外壳用框架菜单：Windows `shell/fenestra_win/mote_fenestra_win_shell.cpp:962`，macOS `shell/fenestra_mac/main.mm:73`；命令表仍是自研 `core/command_table.h`，不是框架 `CommandRegistry`。Windows 真机验收修复提交 `9253482`（菜单标签、连按快捷键） |

### 3.11 深链接 / 文件关联

**框架侧证据**：`include/fns/kernel/file_association.h`、
`include/fns/kernel/protocol_registration.h`；`Runtime::enable_file_open_events` /
`take_pending_documents` / `enable_deep_link_events`（`docs/api.md:90-91`、`:119-121`）；
测试 `tests/file_association_test.cpp`、`tests/protocol_registration_test.cpp`；
提交 `cb644bb`、`0f68829`、`2056f83`、`cc9a938`；Windows 真机报告 TC-SI-02
（`deep_link.opened` 经单实例转发，构建 `568eafc`）。#6 Phase A（统一管线/classify/定向）
三平台真机轮为**载体级验证**（ee_harness，非真实应用）：
`docs/evidence/external-events-20261204/`（macOS M1–M8、Windows W1–W4+注销、Debian
D1–D3d，判据"恰一次/定向/双击不双开"全绿）；§6 矩阵各格层级见
`docs/external-events.md` §12。应用级验收仍归 mdpad 迁移（删除 `instance.forwarded`
自解析 heuristic）后进行。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 无 `register_file_association` / `register_protocol` / `deep_link_scheme`；`shell/mac/Info.plist` 无 `CFBundleDocumentTypes` / `CFBundleURLTypes` |
| `mdpad` | 部分用 | 文件关联：Windows `src/main.cpp:118-130` 调 `register_file_association`（`.md` → `Mdpad.Markdown` → HKCU）；文件打开事件：`src/main.cpp:103` `enable_file_open_events`，`src/commands.cpp:129-140` `take_pending_documents`。Windows H255 真机 PASS：`DOGFOODING.md` 第 4 项（提交 `6679308`、`56b54ed`），#25 再次验证中文路径。**深链接 URL scheme 未用**（未设置 `deep_link_scheme`） |
| `mote` | 部分用 | macOS Fenestra 外壳：`shell/fenestra_mac/main.mm:317` `enable_file_open_events`，`:96` `take_pending_documents`，`shell/fenestra_mac/Info.plist.in` 声明 `CFBundleDocumentTypes`；Windows 关联由自己的 Inno Setup 注册（`packaging/mote.iss`、`docs/技术方案.md:106`），不是框架 `file_association`。**深链接 URL scheme 未用**；Fenestra 外壳的关联链路无真机验收记录 |

### 3.12 全局快捷键（#8 WP1）

**框架侧证据**：`include/fns/kernel/hotkey.h`＋`src/kernel/hotkey.cpp`（组合解析/归一，
表驱动 `tests/hotkey_combo_test.cpp`）；Runtime 注册表与命令面
`src/kernel/runtime_hotkey.cpp`（`hotkey.register|unregister|list`，`exec_on=Main`，
capability 同名；命中经派发闭包 post 回 UI 线程＋`hotkey.pressed`）；后端
`win32_hotkey.*`（message-only sink＋`RegisterHotKey`）、`cocoa_hotkey.*`（会话级
CGEventTap 旁路）、`x11_hotkey_gtk.*`（root 窗四变体 `XGrabKey`＋BadAccess 收口）。
实现 `0caedeb`，设计口径 `docs/catchup-window-system.md` §3.1/§4，API 契约
`docs/api.md` §5「全局快捷键」。

**验证层级（如实）**：契约测试 `tests/hotkey_test.cpp`（FakePlatform 记录序、
Conflict/Forbidden 透传、WrongThread 拒绝、A② 线程收口、析构全量注销）＋mac 真触试
`tests/hotkey_cocoa_tap_test.mm`（HID 自注入，本机实跑 Passed＝有辅助功能权限环境；
按本文档口径属 e2e，**不构成真机验收**）。物理实按、Win200/H255 跨进程占用对撞、
Debian13 Xvfb grab＋xdotool 注入均未跑；Win/X11 编译档自推送起由 CI 复验。
（该段＝2026-12-05 上午口径，真机档见下。）

**2026-12-05 真机档（#8 追赶轮，驱动 `examples/system_showcase/main.cpp`，
证据 `docs/evidence/fns8-real-20261205/`）**：

- **Win200（console 会话 1，注入档＝脚本 `keybd_event`）**：`REGISTER status=ok`＋
  `LIST count=1`；注入 `Ctrl+Alt+F12` 一次 → `HIT seq=1`＋`SUMMARY hits=1`（恰一次）
  ＋框架行 `hotkey.pressed`；**重叠**双进程同组合 → `status=conflict`／RC=3；
  异组合（F12＋F11）并存双 ok；主进程退出后重注册 ok。**会话 0（ssh 服务会话）
  `RegisterHotKey` 失败 gle=1459（`net helpmsg`＝需交互式窗口站）→ 映射
  `Status::Failed`，属窗口站约束非产品**（PS P/Invoke 同配置反证，见
  `win200/` 与本文档 §6 注）。物理实按档＝待真人。
- **mac（本机，同进程 HID 注入档）**：`ctest -R hotkey_cocoa_tap` #80 Passed 1.11s
  （命中恰一次＋autorepeat 过滤＋回调落主线程＋注销后静默）。跨进程 osascript
  `CGEventPost(kCGHIDEventTap)` 不达会话 tap（合成事件路由限制，非产品）。物理按键
  档＝待真人。
- **Debian13（Xvfb）**：`XGrabKey` 注册 ok；重叠同组合 → `status=conflict`／RC=3
  （BadAccess 收口生效）；异组合并存 ok；退出后重注册 ok。**触发面本轮不可证**：
  `xdotool`（XTEST）注入下 F12 的 KeyPress 未作为事件送达，且**独立纯 C
  `XGrabKey`＋同注入探针亦不触发**（同配置反证）⇒归因 Xvfb/xdotool 键路，
  非 fenestra 派发路径；真 X 会话（`:0`＝lightdm greeter，xauth root 属主）从 ssh
  不可用 ⇒ 触发档留待真人/真桌面。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 非 Fenestra |
| `mdpad` | 未用 | 无 `hotkey.register` 调用与 `hotkey.pressed` 订阅（#8 WP1 落地评论后接线另计） |
| `mote` | 未用 | 快捷键为外壳自研菜单加速器，非框架全局热键 |

### 3.13 开机自启（#8 WP2）

**框架侧证据**：Platform 可选能力四虚函数（`configure_autostart` /
`autostart_supported` / `set_autostart` / `autostart_enabled`，默认零破坏，
`include/fns/kernel/platform.h`）；Runtime 守卫与命令面
`src/kernel/runtime_autostart.cpp`（`app.autostart_set|get`，`exec_on=Main`，
capability 同名；app_id 与 WebView2 用户数据目录同源解析）；后端
`win32_autostart.*`（HKCU Run＋回读路径比对）、`cocoa_autostart.*`
（SMAppService.mainApp，13+）、`x11_autostart_gtk.*`（XDG autostart 桌面项，
临时文件＋rename）。实现 `84b72f7`，设计口径
`docs/catchup-window-system.md` §3.2/§4，API 契约 `docs/api.md` §5「开机自启」。

**验证层级（如实）**：契约测试 `tests/autostart_test.cpp`（FakePlatform 记录序、
app_id 注入/回退、幂等覆盖写、真状态回读锚——缓存变异实测必红 4 FAIL、payload
严格解析、WrongThread 拒绝、null 后端零破坏）；单测零触碰真实注册表/登录项/家目录。
三后端真机档（Win `reg query` 回读＋重启拉起、mac 系统设置登录项读数、Debian13
会话实拉起）均未跑，仅 mac 本机编译＋契约测试实跑；Win/X11 编译档自推送起由 CI
复验。按本文档口径＝**契约测试绿，非真机验收**。（该段＝2026-12-05 上午口径，
真机档见下。）

**2026-12-05 真机档（#8 追赶轮，同上证据目录）**：

- **Win200**：`SET action=on status=ok`＋`GET enabled=1`，外部探针
  `reg query HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 实读
  `fns-system-showcase    REG_SZ    "D:\fns8r\build\Release\system_showcase.exe"`；
  `off` 后该值消失（`reg query /v` 回报不存在）＋`GET enabled=0`。**重启拉起档＝待
  真人**（需重启该机，会打断并行会话）。
- **mac**：`on` → `GET enabled=1`（`SMAppService.mainApp` 状态真回读，裸二进制亦可
  注册）；再跑一次 `get` 仍 1（跨进程读＝非内存缓存）；`off` → `GET enabled=0`。
  系统设置登录项观感＝待真人（`sfltool dumpbtm` 需 root，本机未取）。
- **Debian13**：`on` → `~/.config/autostart/fns-system-showcase.desktop` 落盘，逐字
  含 `Exec=/home/lin/fns8r/build/system_showcase --restored`（`--args` 透传到位）、
  `X-GNOME-Autostart-enabled=true`、`Hidden=false`；跨进程 `GET enabled=1`；
  `off` → 文件删除＋`GET enabled=0`。**会话实拉起＝待真人桌面会话**（该机当前
  无用户 X 会话，仅 lightdm greeter）。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 非 Fenestra |
| `mdpad` | 未用 | 无 `app.autostart_*` 调用（#8 WP2 落地评论后接线另计） |
| `mote` | 未用 | 自启为安装器/壳自研，非框架能力 |

### 3.14 窗口状态持久化（#8 WP3）

**框架侧证据**：`WindowState`/clamp/序列化纯函数段 `include/fns/kernel/window_state.h` ＋
`src/kernel/window_state.cpp`（`Window::apply_state` 统一入口：先 clamp 再交后端
`apply_state_raw`）；Runtime 侧 `src/kernel/runtime_window_state.cpp`（装配期恢复、
关窗/退出快照、`window.get_state|apply_state` 命令，`exec_on=Main`、capability 同名）；
配置 `RuntimeConfig.window_state_file|restore_on_start`（空路径＝特性关闭，裁决 C）；
`MonitorInfo` 扩展 work area 四字段（Win=`GetMonitorInfo.rcWork`、mac=`visibleFrame`
（枚举迁 ObjC++ TU `src/kernel/system_monitors_macos.mm`，物理像素换算）、X11=
`_NET_WORKAREA` 采信前与 CRTC 几何求交兜底、缺失保持 0 回落全屏）。设计契约
`docs/catchup-window-system.md` §3.3，API 契约 `docs/api.md` §5。

**验证层级（如实）**：契约测试两份——`tests/window_state_serialize_test.cpp`（clamp
64px 边界/完全离屏/跨屏负坐标/work area 语义/空列表透传＋serialize 往返与非法形态）
与 `tests/window_state_test.cpp`（FakePlatform restore 时序、退出/关窗快照写盘、
损坏整体回落、命令面与 null 后端零破坏）；mac 本机 ctest 实跑绿。三端真机档
（真实多屏/任务栏几何下恢复、跨 DPI 反推、X11 无 EWMH WM 回落）均未跑；Win/X11
编译档自推送起由 CI 复验（X11 TU mac 不编译，推前已走 Debian13 `-fsyntax-only`
序检）。按本文档口径＝**契约测试绿，非真机验收**。（该段＝2026-12-05 上午口径，
真机档见下。）

**2026-12-05 真机档（#8 追赶轮，同上证据目录；三端均＝日志行＋落盘文件逐字对拍）**：

- **Win200**：首次默认落位 26,26 → `MOVE_APPLY applied=1 clamped=0 to=300,260`＋
  `GEOMETRY_AFTER_MOVE x=300 y=260`，退出快照文件逐字
  `{"x":300,"y":260,"width":640,"height":420,"maximized":false,"version":1}`；
  重跑 `RESTORED_GEOMETRY x=300 y=260`（恢复精确）；离屏预写 (90000,90000) →
  回落 640,306（工作区居中）；损坏 `{"x":1}` → 框架行
  `window.state_corrupted reason=entry_invalid`＋默认几何回落 104,104；
  `--maximize` → `max=1` 且文件 `"maximized":true`。
- **mac**：`window.state_restored clamped:false`＋`x=300 y=260` 逐字；离屏 →
  `clamped:true` 1600,834；损坏 → `entry_invalid`＋默认回落 1280,324；
  `--maximize` → `max=1`、快照文件 `"maximized":true` 且几何 3840×1930＝Retina
  物理像素减菜单栏（顺带证 `WindowState` 物理像素口径在 mac 侧成立）。
- **Debian13**：restore `x=300 y=260`；离屏 → 320,190（1280×800 居中）；损坏 →
  `entry_invalid`＋默认回落；**maximize 时序注记**：`gtk_window_maximize` 异步，
  调用同拍读到的仍是 `max=0`，但退出快照文件为 `"maximized":true` 且恢复几何
  1280×776（＝xfwm4 扣除 24px 标题栏后的最大化尺寸）⇒标志位经 WM 处理后正确持久，
  「即时读数 max=0」属驱动探针时序而非产品。**裸 Xvfb 无 WM 时最大化几何不生效**
  （WM 职责，环境档）。跨 DPI／双屏拔线 clamp＝待真人（H255）。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 非 Fenestra |
| `mdpad` | 未用 | 无 `window.get_state/apply_state` 调用与 `window_state_file` 配置（接线另计） |
| `mote` | 未用 | 窗口位置由壳自存，非框架能力 |

### 3.15 无边框窗口 / 拖拽区 / 透明（#8 WP4）

**框架侧证据**：单一真源纯函数段 `include/fns/kernel/window_frameless.h`＋
`src/kernel/window_frameless.cpp`（`Rect`/`FramelessHit`/`hit_test_frameless`/
`parse_drag_regions`，超限与非法元素整体拒绝不半应用）；`WindowOptions.frameless/
transparent` 与 `Window::set_drag_regions|start_drag|maximize|unmaximize`（默认后端
只记账，三实后端覆写）；命令面 `src/kernel/runtime_frameless.cpp`（四命令，
`exec_on=Main`、capability 同名）。后端：Win=`win32_frameless.*`（`WS_POPUP`＋按需
`WS_THICKFRAME`、`WM_NCHITTEST`→HT 码、DWM 在位才 `WS_EX_LAYERED` alpha255 基座＋
WebView2 `Controller2` 背景全透）；mac=`cocoa_frameless_style.*`（**透明标题栏＋
全尺寸内容**形态，非 §3.4 字面 borderless——保 Cmd+W/菜单键路由，偏差如实）＋
`performWindowDragWithEvent`/`zoom:`；X11=`x11_window.h` button-press 过滤→
`begin_move_drag`/`begin_resize_drag`＋`set_decorated(FALSE)`＋RGBA visual（无合成器
不透明回落）。设计契约 `docs/catchup-window-system.md` §3.4，API 契约 `docs/api.md` §5。

**验证层级（如实）**：契约测试 `tests/window_frameless_test.cpp`（21 例命中表、
payload 严格解析与快照不变锚、64/65 上限边界——截断变异实测必红 3 FAIL、命令面与
null 后端零破坏）；mac 本机 ctest 实跑绿。三端真机档（无边框拖动/贴边吸附/缩放条、
透明镂空观感、mac 形态偏差复核、X11 各 WM 拒绝 resize 的降级档）均未跑；Win/X11
编译档自推送起由 CI 复验（X11 TU 已走 Debian13 `-fsyntax-only`，其中
`gtk_window_begin_resize` 误名即该序检翻红后改 `gtk_window_begin_resize_drag`）。
按本文档口径＝**契约测试绿，非真机验收**。（该段＝2026-12-05 上午口径，真机档见下。）

**2026-12-05 真机档（#8 追赶轮，同上证据目录；均含驱动内可见面板 HTML 以留观感图）**：

- **Win200（console 会话 1）**：日志 `WINDOW_SHOWN open=1 frameless=1 transparent=1`
  ＋`DRAG_REGIONS/MAXIMIZE/UNMAXIMIZE status=ok`；外部 P/Invoke 探针
  `GetWindowLongW`＝`style 0x96040000`（逐位解码＝`WS_POPUP|WS_VISIBLE|
  WS_CLIPSIBLINGS|WS_CLIPCHILDREN|WS_THICKFRAME`，**caption 位 0**）＋
  `exstyle 0x00080100`（**`WS_EX_LAYERED` 在位**，透明基座）＋`IsWindowVisible=1`；
  `CopyFromScreen` 观感图 `win200/res/wp4b-screen.png`。拖动/贴边吸附手感＝待真人。
- **mac**：同日志行绿＋圆角半透明面板实拍 `mac/frameless-transparent.png`（无 OS
  标题栏＋圆角外透出桌面）。`performWindowDragWithEvent` 拖动手感与 §3.4 形态偏差
  复核＝待真人。
- **Debian13（Xvfb）**：外部探针 `xprop _MOTIF_WM_HINTS = 0x2, 0x0, 0x0, 0x0, 0x0`
  （＝`MWM_HINTS_DECORATIONS` 且 decorations=0 ⇒ 无装饰）＋`xwininfo Depth: 32`
  （RGBA visual 已选）＋`Map State: IsViewable`（不崩）＋同日志行。**Xvfb 截图全白**
  为既有判例 ⇒观感与合成器透明降级为「样式＋深度＋存活」三料；真实 WM 下
  resize 拒绝降级档＝待真人。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 非 Fenestra |
| `mdpad` | 未用 | 无 `frameless`/`window.start_drag` 调用（#14 CSS 拖拽另计） |
| `mote` | 未用 | 无边框为壳自研窗型，非框架能力 |

### 3.16 shell 命令集 / sidecar（#9 WP1–WP4）

**框架侧证据**：命令面 `include/fns/kernel/shell_commands.h`＋`src/kernel/shell_commands.cpp`
（`shell.execute/spawn/kill`，payload 严格守卫、参数模板字面段＋`{n}` 占位匹配、进程内
kill 注册表）；执行半段 `shell_commands_exec_{win32,posix}.cpp`——Win＝`CreateProcessW`＋
MSVCRT 宽参数引号、超时 `TerminateProcess`、spawn `DETACHED_PROCESS`，POSIX＝fork＋exec
argv 数组（子进程 `setsid` 自持会话）＋逐进程 SIGTERM→SIGKILL 升级，**任何平台不拼 shell 命令行字符串**；配置 `[[shell.allowed]]`
（表数组＝自定义解析器首个净新增语法，`args` 引号感知拆分）＋装配 `runtime_shell.cpp`
（未声明＝不注册＝网关 `not_found`；`$APPDIR` 注册期展开）；捆绑面 `fns build`
`[[package.resources]]` 落盘（`tools/cli/src/package_resources.*` 与内核词法同步纪律）＋
`fns init` 随带注释态 Fenestra.toml 样例。测试：`tests/shell_commands_test.cpp`（守卫表驱动）
＋`tests/shell_exec_test.cpp`（真进程＝测试自身 `--fns-shell-stub` 桩：echo/stderr/pidsleep/
chatter，超时杀、无孤儿、截断旗）＋`leak_probe cmds` 稳态回归（`e2e_cmd_plane_leak`）。

**验证层级（如实，2026-12-05 真机轮收档）**：mac 本机 ctest 92/92 实跑绿（含 shell_exec
真进程桩）基础上，**macOS＋Debian13 真机全量绿**——Debian13 隔离全新构建 0 error＋xvfb
ctest 80/80（由 WP 期 `-fsyntax-only` 档升级）；sidecar 端到端判据组（PARSE→`$APPDIR`
展开→EXEC_GIT 真跑→空格/中文/引号注入逐字→EVIL/TEMPLATE `forbidden`→MISSING
`not_found`）mac/Debian 两线逐字一致。**Win200 真机（relay 实机）**：内核侧全链路绿＝同
判据组实测逐字（`%PATH%` 未展开、元字符未逃逸、ARGV 原样入子进程），26 件证据留
`D:\fns9-wp4-evidence\`；两处红均在测试/工具侧且已根修——① `leak_probe cmds` payload 漏
模板字面段（`72fafd3`，＝windows CI 四连红同源，非产品缺陷）；② `fns build` 资源打包把
TOML UTF-8 narrow 串直接构造 `fs::path`，Windows 按 ANSI 代码页双重编码（中文→涓枃
落盘，`601ef4d` 改宽字符路径；旧红实证＝Win200 落盘目录实拍，回归判据＝
`cli_package_resources` 非 ASCII dest 用例于 windows runner）。Windows 真进程桩/首编档＝
CI windows runner 实跑定账（@`80aedc1` 全绿；`e2e_cmd_plane_leak` 修后待 CI 复验）。三平台
外网档与 H255 真机档未跑。按本文档口径＝**契约＋三平台真机判据组已验，Windows 打包
修复待 CI 回归收账**。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 无 `[[shell.allowed]]`/`shell.*` 调用 |
| `mdpad` | 未用 | sidecar 走自研 dev-server 进程，非框架命令面 |
| `mote` | 未用 | 无 shell 白名单声明 |

### 3.17 http.fetch 框架代理（#9 WP2）

**框架侧证据**：传输层自 updater 抽取为 kernel 公共层（`include/fns/kernel/http_transport.h`
＋`src/platform/http/{winhttp,curl,apple}.cpp`，updater 薄别名转发不破 API）；三后端平台
自动重定向全部关闭（curl `FOLLOWLOCATION 0`、WinHTTP `REDIRECT_POLICY_NEVER`、
NSURLSession delegate 改判），重定向环由命令层驱动、逐跳 `Location` 过 origin 白名单（≤5
跳）；命令面 `src/kernel/http_commands.cpp`（非法 UTF-8＝`failed`、`max_response_bytes`
截断置 `truncated`、UA 默认 `fenestra-http/1.0`）；配置 `[http]` 节复用标量＋列表语法零
新增解析面；与 `[security].allowed_connect_origins`（CSP 页内直连）两条独立闸。测试：
`tests/http_commands_test.cpp`（Fake 传输守卫＋环回真传输重定向环，复用
`tests/support/local_http_server`）。

**验证层级（如实，2026-12-05 收档）**：mac 本机 ctest 环回档绿；unix(curl)/windows(winhttp)
传输选型首编与环回档＝CI 真 runner 实跑定账（@`80aedc1` 全绿，含 RouteSpec NSDMI gcc
判例修复）；**Debian13 真机**＝隔离全新构建＋xvfb ctest 80/80 全绿（含
`http_commands_test` 真 curl 传输环回重定向环）。Win200 未单测 fetch 探针——环回 fetch
＋传输句柄稳态档＝windows CI `e2e_cmd_plane_leak`（探针修复 `72fafd3` 后待 CI 复验）；
三平台外网真机档未跑。按本文档口径＝**契约＋环回真传输三档已验，外网档未跑**。

| 应用 | 使用情况 | 证据 |
| --- | --- | --- |
| `xiaotu-inventory` | 未用 | 无 `[http]` 声明 |
| `mdpad` | 未用 | 更新走 updater，非 fetch 命令面 |
| `mote` | 未用 | 无 `[http]` 声明 |

### 3.18 X11 webview 竖排挂载塌高修法（#27，2026-12-06 落地）

**缺陷与修法**：`src/platform/linux/x11_webview.cpp` 原以 `gtk_container_add` 把
webview 挂进 `X11Window::content()` 竖排 GtkBox（`x11_window.h`），GtkBox 上等价
`pack_start(expand=FALSE, fill=FALSE)`，webview 塌成 1 像素高（真机页内
`innerHeight=1`、指针事件全空＝输入面死）。修法＝
`gtk_box_pack_start(GTK_BOX(container), web_, TRUE, TRUE, 0)`（码笔 `feae5c4`）；
同笔在 `tests/gtk_window_lifetime_test.cpp` 新增分配断言
`check_webview_fills_content_box`（挂后 640×≥400）。

**验证层级（如实，2026-12-06 Debian13 真机收档）**：
`docs/evidence/fns27-x11-20261206/`（70 原件＋MANIFEST，钉基线 `4c088bd`／site
`b2bc0ae`）。修复态三件同向：click-probe exit 0／`clicked=1 conclusive=1`
（run1、run12 复跑；run12 另有 `click-report.json`＝`clicked:true`／
`conclusive:true` 原件）；插桩页内几何 `innerHeight 1→800`＋`elemAt:"fns-ext-probe"`
（载体＝run6 探针件原件，修复前同字段＝1 见 #14 档案 run13；run3 为同型跑，仅结论线
`clicked=1 rejected=2 conclusive=1`）；全量 `xvfb-run -a ctest` **85/85**，其中
`gtk_window_lifetime #67 Passed 0.22s`＝新断言在 Xvfb 下实跑非跳过。变异反向锚
（单行还原 `gtk_container_add`）：金路报告与 #14 档案原件**逐字节相同**
（report `7d64f03c…`／log `8290147…`，run7b/run10 双侧）＋ click-probe 翻红
exit 2／`clicked=0 conclusive=0`（run8）⇒ 红绿翻转完全由该行承担，selftest 观测
面不受布局改动影响。CI 面：ubuntu job 的 ctest 不在 Xvfb 下跑，gtk 测试整族
return 77 跳过 ⇒ **该断言 CI 不可判定，判据在真机档**（如实记录，未塞永绿用例）。
mac/windows：X11 TU 不在其编译分支（CMakeLists 平台门），本笔零编译影响。按本文档
口径＝**真机档已验（Xvfb 三件同向＋变异锚闭合），物理鼠标／真 WM 会话仍承 #14
未覆盖项**。

**#14 wininfo 佐证口径勘正（dated 2026-12-06）**：#14 证据档
（`docs/evidence/fns14-x11-20261206/`）把「toplevel 唯一子窗 `1x1+-1+-1`」列为原生
侧独立佐证一环。本轮 run2b 对该子窗 `xwininfo -id` 实测 **`Class: InputOnly`**＝
WebKitGTK 常驻 IME/表面助手窗，修复前后两态恒在且不随 webview 分配变化 ⇒
**wininfo 子窗几何不是塌高的有效判别器**；X11 webview 布局的判别以页内
`innerHeight`/`elementFromPoint`＋自击回执为准。#14 归档原件按证据件规矩不改写，
勘正以本节为准（其 README 档位索引同口径阅读）。

**残项（本笔范围外）**：同文件 `on_decide_policy` 对
`WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION`（`target="_blank"`）仍静默丢弃，
本笔仅评估未改行为。该机头文件实测（webkit2gtk-4.1 2.54.3）：新窗策略决策对象
无公有 URI 访问器，可落点＝`create` 信号（载荷 `WebKitNavigationAction*` 取
request URI），与 Windows `NewWindowRequested`／mac `decidePolicyForNavigationAction`
同形；建议拆独立一笔按 `url_policy` 分派（含 `navigation.intercepted` 诊断上报）。

**主干化追注（dated 2026-12-06，上文原句不改写）**：本节自 `fix/x11-webview-fill@061f14b`
重放入主干（采 L4 路线时只摘了 §6/§7 索引行，故整节晚到）。上文「码笔 `feae5c4`」＝分支
原件提交，已在主干化时等价重放为 **`c9ce8b8`**（`patch-id --stable` 相同；实测该笔为主干
现顶祖先），其 CI 定账已收＝run `47620036402` per-job 七面全 success（`windows`／`quality`／
`unix (ubuntu-24.04)`／`unix (macos-latest)`／`perf`×2／`bench-history`；ubuntu 无 X 该断言
仍 77 跳过＝判据真源落真机档的口径不变）。残项段「建议拆独立一笔」**已由 #31 承接**
（`bug`，open，正文含 `create` 信号落点与三平台对齐分派评估）⇒ 本处即闭环，后来者勿再据
本节原句另立。

## 4. 三段结论

### 4.1 已实现但没有任何真机验证证据（狗粮优先去的地方）

1. **关于页**（`about`）
   - 原始调查时实现与单测只在工作树；现已由 `85e0838` / `e7089a7` 提交到 `main`。
   - 原始调查时唯一接线是 mdpad 的未提交工作树（`src/main.cpp:75-80`、`frontend/src/main.ts:306-311`）；本次未复核其当前状态。
   - 原始调查时没有真机记录；「框架已提交」不等于「应用已采用或已验收」。

2. **托盘**
   - `src/kernel/tray.cpp` + 三平台实现存在，但测试只用 `FakePlatform`
     （`tests/system_ui_test.cpp:154` 起），没有真实托盘图标的验收记录；三个应用均未使用。

3. **`fs.write_atomic`**
   - 原始调查时只有工作树实现与测试；现已由 `95ca0c1` 进入 `main`。当时没有应用调用。

4. **`fs.stat`**
   - 原始调查时只有工作树实现与测试；现已由 `95ca0c1` 进入 `main`。截至原始调查时点，三个应用都没有 `fs.stat` 调用或授权
     （mdpad 当时的工作树只授权 `fs.read` / `fs.write`，见 `src/main.cpp:109-110`）。

5. **多窗口（专项真机）**
   - 有单测（`tests/runtime_test.cpp`）与 e2e（`examples/multi_window_smoke`，
     `0446b2d`），但没有真机验收报告或清单。
   - mote Fenestra 外壳真实使用，但 `9253482` 的真机修复只覆盖菜单/快捷键/PDF，不能当作
     多窗口验收。

6. **诊断事件的前端消费**
   - `navigation.intercepted` / `csp.violated` / `asset.miss` 有框架实现与单测
     （`tests/navigation_test.cpp`、`csp_test.cpp` 等），但三个应用都没有订阅这些主题；
     无真机消费记录。

7. **mote Fenestra 外壳的 `fns_updater` 桥接（工作树）**
   - `modules/update-fenestra/`（`update_fenestra.h` / `.cpp`）未跟踪；
     `native/CMakeLists.txt` 工作树为 Fenestra 外壳加 `MOTE_FENESTRA_UPDATER=1` 并链接
     `fns_updater`；`shell/win/updater_win.cpp`、`shell/mac/updater.mm` 增加框架分支。
   - 只有未跟踪单测 `native/tests/update_fenestra_tests.cpp`（keyring/验签/用途隔离）；
     没有提交哈希，没有真机或 e2e 记录。这是“框架更新模块被真实应用采纳”的第一条
     路径，但当前只停在未提交工作树。

8. **全局快捷键（#8 WP1，2026-12-05 落地）**
   - 框架侧契约测试＋mac tap 自注入实跑绿（`0caedeb`，见 §3.12）；三端物理/真人真机档
     均未跑，应用零接线。狗粮优先级：Win200/H255 跨进程占用对撞、Debian13 Xvfb 注入、
     mac 物理实按，随后 mdpad 接线。
   - 2026-12-05 真机档追加：Win200 console 会话注入＋占用对撞绿；mac tap 用例绿；
     Debian13 注册/冲突/并存绿但**触发面因 Xvfb 键路不可证**（纯 C 同配置反证）。
     余＝物理实按（三端）与应用接线。

9. **开机自启（#8 WP2，2026-12-05 落地）**
   - 框架侧契约测试绿＋真状态回读锚变异必红（`84b72f7`，见 §3.13）；三后端真机档
     （Win 注册表回读＋重启拉起、mac 登录项读数、Debian 会话拉起）均未跑，应用零接线。
     狗粮优先级：H255 `reg query` 回读＋真人重启、mac 系统设置登录项、Debian13 桌面项
     内容断言，随后 mdpad 接线。
   - 2026-12-05 真机档追加：Win `reg query` 回读＋值消失、mac SMAppService 开关回读、
     Debian13 `.desktop` 内容与删除断言全绿。余＝重启/会话实拉起（需真人，会打断机器）
     与应用接线。

### 4.2 多个应用各写了一份（重复实现风险）

| 能力 | 重复实现 | 具体文件 |
| --- | --- | --- |
| 文件对话框 | Fenestra / mote / xiaotu 三套 | Fenestra：`src/platform/*/*dialog*`；mote：`shell/win/dialogs.cpp`、`shell/mac/dialogs.mm`；xiaotu：`shell/win/main.cpp`（`IFileDialog`）、`shell/mac/webview.mm`（`NSOpenPanel` / `NSSavePanel`） |
| 单实例 | Fenestra / mote 默认壳 / xiaotu 三套 | Fenestra：`src/kernel/single_instance*`；mote：`shell/win/main_window_documents.inc:57`（`FindWindowW`，提交 `8c55319`）；xiaotu：`shell/win/main.cpp:1844`（`CreateMutexW`） |
| 自动更新 | Fenestra / mote / xiaotu 三套（mote 工作树正在把清单/验签/下载切到 Fenestra） | Fenestra：`updater/`；mote：`modules/update/` + `shell/win/updater_win.cpp` + `shell/mac/updater.mm`（Sparkle），工作树另有未提交的 `modules/update-fenestra/` 桥接；xiaotu：`core/{include,src}/*update*` + `shell/win/{updater_win,update_downloader,shell_relayup}.*` + `shell/mac/updater.mm`（Sparkle） |
| 关于页 | Fenestra / mote / xiaotu 三套 | Fenestra：`about.h` / `about.cpp`（原始调查时未提交，现已进入 `main`）；mote：`shell/win/about_dialog.cpp`、`shell/mac/about_window.mm`；xiaotu：`shell/win/main.cpp:1198`、`shell/mac/webview.mm:978` |
| 日志 | Fenestra / mote / xiaotu 三套 | Fenestra：`src/kernel/log.cpp`；mote：`shell/fenestra_win/mote_fenestra_win_shell.cpp:76` 的 `LogLine`（默认壳另有自研日志）；xiaotu：`shell/win/shell_log.cpp` |
| 菜单 / 命令表 | Fenestra / mote / xiaotu 三套 | Fenestra：`menu.h` + `tools/cmdgen/`；mote：`core/command_table.h` + `shell/win/menus.cpp` + `shell/mac/menus.mm`；xiaotu：`shell/mac/webview.mm:972`（`NSMenu`）+ 服务端命令 |
| 拖放 | Fenestra / mote 两套 | Fenestra：`src/platform/*/...drop*`；mote：`shell/win/drop_target.cpp` + `shell/mac` 的 `NSDraggingDestination` |
| 多窗口 | Fenestra / mote 两套 | Fenestra：`Runtime::create_window`；mote：默认壳自己的窗口注册表与 `main.cpp` 消息循环（`shell/win/main_window*.inc`、`shell/mac/main_window.mm`） |

风险提示（基于文件事实，不做产品判断）：

- 同一能力三套实现意味着同一类平台坑（Windows 宽字符路径、对话框过滤器 glob、更新验签、
  单实例 fd 继承）会被重复踩。mdpad 的 `DOGFOODING.md` 已经记录了其中多起
  （#25 argv 编码、#10 对话框线程约束、#18 单实例 CLOEXEC）。
- mote 的默认壳与 Fenestra 外壳并存，拖放/多窗口/菜单各有两套路径，最容易出现
  “修了 A 壳、B 壳仍旧”的回归。

### 4.3 原始调查时框架有但三个应用都没用

> 本节结论只描述原始调查时点；「框架有」的当前提交状态已单独注明，外部应用是否后来采用未在本次复核范围内。

| 能力 | 原始证据 | 备注 |
| --- | --- | --- |
| 托盘 | 三个应用均无 `TrayIcon` / 平台托盘调用；框架测试只用 `FakePlatform` | 可能是设计过度（这三个应用都不是常驻托盘类产品），也可能是没被需要 |
| 深链接 URL scheme | 三个应用均未设置 `deep_link_scheme` / 未调用 `register_protocol`；框架只有 `docs/acceptance-windows-report.md` 的转发链路真机证据 | 文件关联被 mdpad 使用，但“URL scheme 深链接”没有应用需求证据 |
| `fs.write_atomic` / `fs.stat` | 三个应用均无 `fs.write_atomic` / `fs.stat` 调用；框架已提交（`95ca0c1`，tag `v0.1.1-beta.108`） | 三个应用都做整文件覆盖写，暂无原子写 / stat 需求证据 |
| 关于页 | 框架已提交（`85e0838` 起，`e7089a7` 扩展）；三应用发布版本均未使用；mdpad 仅未提交接线 | 新能力，可能正在被 mdpad 采纳；当前只能算“框架有、应用未用” |

## 5. 未能确认 / 证据边界

- **关闭/退出/会话结束的覆盖边界（2026-12-03 核对）**：`window.close_requested` 覆盖
  macOS、Windows、Linux 的普通窗口关闭（`WM_CLOSE` / GTK `delete-event`）。应用级
  `quit_guard` 的普通退出拦截仅 macOS arm（Cmd+Q、菜单退出、Dock 退出）；注册
  `quit_guard.save` 后为「保存 / 不保存 / 取消」三选一，未注册时降级为二选一。
  系统会话结束统一走 `app.session_end`：Windows `WM_QUERYENDSESSION`（`query`）在
  脏窗口且 `guard_session_end` 开启时可同步否决（`ENDSESSION_CRITICAL` 除外），
  `WM_ENDSESSION`（`end`）只通知并触发同步保存；Linux 的 GTK query-end、logind
  `PrepareForShutdown` / `SessionRemoved` 与 SIGTERM 全部只能按 `end` 通知并争取
  同步落盘，不能否决关机/登出。因此 #19 与退出拦截
  都不能概括为“全平台可拦截”：Windows 可拦可取消的会话结束，Linux 只能收尾。
  详见 `docs/api.md`「系统会话结束」。
- **mote Fenestra 外壳的真机验收范围未能确认**：只有提交 `9253482`（Windows 真机修复）
  和 `8bdb7e7`（macOS 退出拦截），没有像 `docs/acceptance-windows-report.md` 那样的
  完整验收清单。单实例转发、拖放、文件关联、以及工作树新增的 `fns_updater` 桥接
  在该外壳上的真机结果都只能写到“未见记录”。
- **mdpad 的关于页与 fs.stat**：原始调查时仅见工作树接线/调用状态，未提交；本文保留当时记录。Fenestra 框架侧能力现已进入 `main`，但 mdpad 自身是否提交、是否授权及是否完成真机验收，本次未重新核查。
- **xiaotu-inventory**：已确认不消费 Fenestra（全仓 0 引用），因此不存在“框架能力未验证”
  的问题；它的自研实现只用于「重复实现」结论。
- **诊断事件**：框架有实现与单测，但没有应用订阅；是否有真机消费，未能确认。
- **托盘**：三平台实现存在，但仓库内没有真机截图/验收记录，未验证。

## 6. 证据索引（按仓库）

**fenestra**

- 单实例 / 深链接 / 崩溃 / 无障碍 / 异步 IPC 的真机报告：`docs/acceptance-windows-report.md`
  （构建 `568eafc`，功能提交 `3fa6a95`）
- 对话框：`tests/dialog_test.cpp`；`9d4b5e5`、`4ef7388`
- fs：`tests/fs_commands_test.cpp`；`9dbe1e8`、`36a799e`、`712f42f`、`2249905`；
  `fs.write_atomic` / `fs.stat` 原始调查时未提交，后续提交为 `95ca0c1`
- 单实例：`tests/single_instance_test.cpp`；`a3012d1`、`cc9a938`、`3211c79`
- 拖放：`tests/file_drop_test.cpp`、`tests/win32_file_drop_integration_test.cpp`；`1a88933`
- 托盘：`tests/system_ui_test.cpp`（`FakePlatform`）；`cb644bb`
- 多窗口：`tests/runtime_test.cpp`、`examples/multi_window_smoke`；`0446b2d`
- 更新：`updater/tests/*`、`examples/update_smoke`；`2d4dc65`、`20b8e1b`、`6fec351`、`4f935e8`
- 关于页：`tests/about_test.cpp`；原始调查时未跟踪，后续提交为 `85e0838`，扩展为 `e7089a7`
- 日志 / 崩溃 / 诊断：`tests/log_file_test.cpp`、`tests/crash_test.cpp`、
  `tests/observability_test.cpp`；`490146f`、`4c6278b`、`2184c95`、`1a4e4e0`、`31264ad`
- 菜单 / 命令表：`tests/standard_edit_menu_test.cpp`、`tests/cmdgen_test.cpp`；
  `cb644bb`、`d3f715a`、`5175718`、`9d88cb5`
- 文件关联 / 协议：`tests/file_association_test.cpp`、`tests/protocol_registration_test.cpp`；
  `cb644bb`、`0f68829`、`2056f83`
- X11 webview 输入面（#14 复现 → #27 修法）：复现档 `docs/evidence/fns14-x11-20261206/`（含 2026-12-06
  wininfo 佐证勘正）；修法＝`src/platform/linux/x11_webview.cpp` `gtk_box_pack_start(TRUE,TRUE,0)`＋
  `tests/gtk_window_lifetime_test.cpp` 分配断言，真机档 `docs/evidence/fns27-x11-20261206/`
  （Debian13 Xvfb 三件同向＋变异还原双向锚＋ctest 85/85）；码笔已等价重放为
  `c9ce8b8` 上主干（`patch-id --stable` 同 `feae5c4`，两侧同顶）＋CI 7/7 定账已收
  （ubuntu 无 X 该断言 77 跳过如实记，判据仍落真机档；Release publish=skipped＋0 tag）
- 尺寸对标（#29）：mac arm64 基线 `docs/evidence/fns-size-20261206/`；Windows 平台面／交付面／
  反向锚／真机验收四档 `docs/evidence/fns29-size-20261206/`（同机 ladder／NSIS 实产／strip 等价
  no-op 发现）；Debian13 三面未测＝待裁，见 §7 追记

**mdpad**

- 真机/狗粮记录：`DOGFOODING.md`（#10 对话框线程、#14 文件打开、#15 单实例、#17 fs roots、
  #18 更新端到端、#19 关闭拦截/对话框、#25 中文 argv/文件关联）
- 对话框：`src/commands.cpp:148-282`；`d87ce4f`、`343d5d9`、`5d973a7`
- fs：`src/main.cpp:109-110`、`frontend/src/main.ts:76/100/239`；`75bd335`
- 单实例：`src/main.cpp:69`、`:127-130`；`5528c8c`、`188a8ef`
- 更新：`src/commands.cpp:70-124`；`9288702`
- 关于页：未提交工作树 `src/main.cpp:75-80`、`frontend/src/main.ts:306-311`
- 文件关联：`src/main.cpp:118-130`；`56b54ed`、`6679308`

**mote**

- Fenestra 外壳：`shell/fenestra_win/main.cpp`、`shell/fenestra_mac/main.mm`
- 单实例：`shell/fenestra_win/main.cpp:56`；真机记录未见
- 菜单：`shell/fenestra_win/mote_fenestra_win_shell.cpp:962`、
  `shell/fenestra_mac/main.mm:73`；真机修复 `9253482`
- 拖放：`shell/fenestra_win/mote_fenestra_win_shell.cpp:884`、
  `shell/fenestra_mac/mote_fenestra_shell.mm:276`
- 多窗口：`shell/fenestra_win/mote_fenestra_win_shell.cpp:1721`、
  `shell/fenestra_mac/main.mm:185`
- 文件打开：`shell/fenestra_mac/main.mm:96`、`:317`；`shell/fenestra_mac/Info.plist.in`
- 自研能力：`shell/win/dialogs.cpp`、`shell/mac/dialogs.mm`、`modules/update/`、
  `shell/win/updater_win.cpp`、`shell/mac/updater.mm`、`core/command_table.h`
- 更新桥接（工作树，未提交）：`modules/update-fenestra/include/mote/update_fenestra.h`、
  `modules/update-fenestra/src/update_fenestra.cpp`（未跟踪）；
  `native/CMakeLists.txt` 工作树 diff 为 `MoteFenestraWin` / `MoteFenestra` 定义
  `MOTE_FENESTRA_UPDATER=1` 并链接 `mote_update_fenestra`；
  `shell/win/updater_win.cpp`、`shell/mac/updater.mm` 的 `#if defined(MOTE_FENESTRA_UPDATER)`
  分支只在工作树生效。HEAD `8bdb7e7` 无这些内容

**xiaotu-inventory**

- 非 Fenestra 证据：全仓 `grep -ri fenestra` 0 命中；`CMakeLists.txt` 无
  `FENESTRA_ROOT` / `add_subdirectory`
- 自研对话框：`shell/win/main.cpp`（`IFileDialog`）、`shell/mac/webview.mm:251/360/451/731`
- 自研单实例：`shell/win/main.cpp:1844`
- 自研更新：`core/update*`、`shell/win/updater_win.cpp`、`shell/win/shell_relayup.cpp`、
  `shell/mac/updater.mm`
- 自研关于：`shell/win/main.cpp:1198`、`shell/mac/webview.mm:978`
- 自研日志：`shell/win/shell_log.cpp`
- 自研菜单：`shell/mac/webview.mm:972`

## 7. 挂账与追赶项索引（非证据，仅指针）

> 本节不是能力证据，是 GitHub issue 索引（[LinYuwei82/fenestra/issues](https://github.com/LinYuwei82/fenestra/issues)）。
> 判据写在各 issue 内；issue 关闭或状态变化时以线上为准更新本节，不以本节反推实现状态。

**狗粮挂账（2026-12-16 复盘前冻结，来源 mdpad `DOGFOODING.md`）**

| Issue | 工作组 | 吸收卡点 |
| --- | --- | --- |
| [#3](https://github.com/LinYuwei82/fenestra/issues/3) | WP1 · init 应用名校验与模板切换清理 | 狗粮 #2 / #4 / #3 |
| [#4](https://github.com/LinYuwei82/fenestra/issues/4) | WP2 · bindings 生成期报错 + import 路径闭环 | 狗粮 #7 / #8 |
| [#5](https://github.com/LinYuwei82/fenestra/issues/5) | WP3 · 命令上下文 / 线程诊断 / interactive 超时 | 狗粮 #9 / #10 / #11 |
| [#6](https://github.com/LinYuwei82/fenestra/issues/6) | WP4 · 运行期外部事件统一入口 | 狗粮 #14 剩余（Win/Linux 运行期）/ #15 / #16 |
| [#7](https://github.com/LinYuwei82/fenestra/issues/7) | WP5 · fs capability 粒度 + 逐文件临时 scope | 路线图第 8 项 / #17 结论 |

**追赶项（对标 Tauri 的能力缺口，2026-12-03 建账）**

| Issue | 内容 |
| --- | --- |
| [#8](https://github.com/LinYuwei82/fenestra/issues/8) | 全局快捷键 / 开机自启 / window-state / 无边框拖拽+透明 |
| [#9](https://github.com/LinYuwei82/fenestra/issues/9) | 受 capability 管控的 shell/sidecar 与 http 命令 |
| [#10](https://github.com/LinYuwei82/fenestra/issues/10) | `fns release` 发布一条龙 |
| [#11](https://github.com/LinYuwei82/fenestra/issues/11) | 英文文档 + 2~3 个真实 showcase 应用 |
| [#12](https://github.com/LinYuwei82/fenestra/issues/12) | 帧编解码 fuzz + macOS/Linux 真机验收 + 长跑 soak 证据 |
| [#28](https://github.com/LinYuwei82/fenestra/issues/28) | 窗口运行时原语 / 材质效果 / 通用消息框 / http 流式（设计稿＝`docs/catchup-window-system.md` §9，未批准） |
| [#29](https://github.com/LinYuwei82/fenestra/issues/29) | 尺寸对标履历：Tauri 同机对照 / 跨平台×交付产物实测 / 体积档发布化与代价（mac arm64 基线档已入库＝`docs/evidence/fns-size-20261206/`；Windows 同机 ladder／交付面／反向锚／真机验收四档已入库＝`docs/evidence/fns29-size-20261206/`（2026-12-06）；Debian13 三面未测＝待时段裁定；体积档产品化＝待裁项，未据此入账） |

（2026-12-06 追记，非追赶项而是 bug 线）**X11 webview 输入面 1 像素塌高**：#14 复现档收口后另立 [#27](https://github.com/LinYuwei82/fenestra/issues/27)（`bug`），修法＝`gtk_box_pack_start(TRUE,TRUE,0)` 终结竖排盒塌高，真机三件同向＋变异还原双向锚已入库＝`docs/evidence/fns27-x11-20261206/`（含 MANIFEST 70/70）；码笔已等价重放为 `c9ce8b8` 上主干（`patch-id --stable` 同 `feae5c4`，github／gitee 同顶，旧分支链不复推）＋CI 7/7 定账已收（ubuntu 无 X 该断言 77 跳过如实记；windows `cli_release_exec` Passed 日志锚＋三面 FAILED 0 命中；Release publish=skipped＋0 tag），该行口径＝「真机绿＋CI 已收（断言 CI 面不可判定）」；#14 档「wininfo 子窗几何」佐证口径已同笔勘正（`1x1` 子窗＝WebKitGTK InputOnly 常驻辅助窗，非分配证据）。

与第 4/5 节的关系：追赶项 #8 落地后须按第 1 节状态口径回写第 2 节总览矩阵与各能力条目，不得以"已建 issue"充当任何验证层级。

（2026-12-07 追记，路径口径）**更新模块已改名备用档**：`updater/` → `updater-back/`，
`fns::updater` → `fns::updater_back`，`fns_updater` → `fns_updater_back`，门
`FENESTRA_ENABLE_UPDATER` → `FENESTRA_ENABLE_UPDATER_BACK`（`fns-sign` 另起
`FENESTRA_ENABLE_SIGN`）；Ed25519 与环回 HTTP 桩已中立化到 `crypto/`、`tests/support/`。
**本文件与 `docs/catchup-*.md`／`docs/updater-win-apply.md`／`docs/external-events.md`／
`docs/shell-http-commands.md` 中所有早于该笔的 `updater/…`、`fns::updater::…`、
`FENESTRA_ENABLE_UPDATER` 字样，一律按现 `updater-back/` 一侧读**（历史正文与下游快照
`mdpad`／`mote` 的 `fns::updater` 引用属当时实况，不改写）。重建口径见
`docs/updater-v2-rebuild-plan.md`。

（2026-12-07 二追，同一条口径的边界）**`updater/`、`fns::updater`、`fns_updater`、
`FENESTRA_ENABLE_UPDATER` 这组名字已被 v2 新模块重新启用**（`CMakeLists.txt:380`，
清单谱系 `schema: 2` + `format: "fns-v2"`）。因此上一条"一律按 `updater-back/` 读"只适用于
**早于 WP-1 改名笔**的历史正文与下游快照；**2026-12-07 之后新增的**上述字样按 v2 读。判据＝看该句
所指的清单形态／API：出现 `check_now`、`public_key_hex`、单产物 `url` + hex `sha256`、
`apply_update` 单参重载＝v1 归档；出现 `manifest-feed.json`、`files[]`、base64 `sha512`、
`AutoUpdater` / `UpdaterService` / 事件流＝v2。本文件 §3.7 的 v2 补记即按此口径书写。

> **dated 跨仓锚点校正（2026-12-08 00:38 · 主线）**：本稿引的 mote／xiaotu 行号随下游 12-07「拆分超长源码」集体漂移（mote HEAD `a787bd3`／拆分笔 `ac0cb95`；xiaotu 拆分笔 `0d83ae4`）——现读真源与逐字判据已钉 `docs/updater-electron-comparison.md` 末块「dated 跨仓锚点现读」表；本稿正文不改写。
