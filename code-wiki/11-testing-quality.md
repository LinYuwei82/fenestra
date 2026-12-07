# 11 测试与质量闸门

> 测试统一在根 `CMakeLists.txt` 注册（tests/ 无独立 CMakeLists），`ctest --test-dir build` 执行；质量闸门在 CI `quality` 任务与 `CONTRIBUTING.md` 自查清单。用例数按平台不同不可横比（`platform_stub_test` 等按 `FNS_X11_REAL` 分档）。

## 1. tests/ 分类地图（注册区 `CMakeLists.txt:960-1805`，受 `FENESTRA_BUILD_TESTS` 门控）

> 本机（macOS／`CMAKE_BUILD_TYPE=Release`／全新 configure）`ctest -N` 实测条目数，按门分档：三门全关 **88**、仅 `FENESTRA_ENABLE_UPDATER=ON` **113**、v2+`FENESTRA_ENABLE_SIGN=ON` **115**、仅 `FENESTRA_ENABLE_UPDATER_BACK=ON` **99**、v2+归档+SIGN **126**（WP-9 三例 `security_level`／`pkg_sign`／`cancel_event` 令每个 v2 档 ＋3；WP-10 两例 `electron_feed`／`electron_chain` 再 ＋2；WP-12 一例 `async_download` 再 ＋1）。跨平台/跨档位数字不可横比。
>
> dated 锚点校正（2026-12-07，WP-10 轮）：上一行的档位数字＝WP-10 后在五棵全新树 `build-cnt10-*` 重测（旧档 88/110/112/99/123 是 WP-9 时代的账，保留在重建方案 §20）。本页其余**非更新器**的 `CMakeLists.txt:NNN` 行号是对更早的树量出来的，已随源列表与测试块插入而整体下移，引用前须按字面串重新定位——本轮只实测并改写了更新器相关格子（:378／:426-576／:599-618／:251-373）。
>
> dated 锚点校正（2026-12-07，WP-11 轮）：WP-11 只在 `CMakeLists.txt:100-101` 给 `fns_cli` 源列表插了一行 `release_trust.cpp`（含注释），**该点之后整体 +2**，故上条 WP-10 的账（:378／:426-576／:599-618／:251-373）自此是**存档而非现值**（现值＝:380／:428-578／:601-620／:253-374）。**用例数不变**：v2 单元仍 24、契约仍 1，五态计数 88/112/114/99/125 照旧（本轮在全新树 `build-wp11` 复算＝114）。本轮同时重测并改写了 CLI 注册区（:1245-1301，`fns-sign` 门 :1286-1294）与 §1.1 标题的区段说法——那两处不是 +2，而是更早提交的累计漂移；页内其它非更新器格子仍按上条纪律「引用前按字面串定位」。
>
> dated 计数校正（2026-12-07 顶面轮）：上两条的 88/112/114/99/125 是 **`5f2a3e2` 基线**的账（`build-cnt10-*` 于当日 18:24 configure，不含 WP-12 的用例注册）。本轮在五棵全新树 `build-cnt20-*` @ 顶 `5de7b1b` 重测＝**88／113／115／99／126**；与旧树用例名逐字比对，差集**只有 `async_download` 一条**（它随 `FENESTRA_ENABLE_UPDATER=ON` 注册，故 off／仅 BACK 两档保持 88／99）。旧值在本页保留为**存档**，引用顶面数字须用本条五值。**反向锚**＝任何 `add_test` 增减都会改这五个数，引用前重跑 `ctest -N`，别拿本页历史值当现值。

### 1.1 跨平台单测/契约测（`add_test` 在根 `CMakeLists.txt` 首现 :166、末现 :1933；区段号随源列表插入持续漂移，引用前按用例名 grep 定位）

| 域 | 用例 |
| ---- | ---- |
| 内核/生命周期 | `runtime_test`、`kernel_headers_test`（头文件自包含性）、`runtime_close_test`、`main_thread_dispatch_test`、`quit_guard_test` |
| IPC/帧 | `ipc_test`、`frame_codec_test`（+共享 `frame_test_util.h`）、`async_ipc_test`、`async_ipc_contract_test`（+`async_ipc_test_util.h`） |
| 命令体系 | `command_runtime_test`、`generated_registry_test`（验证入库生成物）、`protocol_registration_test` |
| 事件/安全/导航 | `events_security_test`、`event_forwarding_test`、`navigation_test`、`csp_test`（+`capability_test_util.h`） |
| 配置/状态/i18n | `config_test`（含顶格行数校验用例）、`state_test`、`i18n_test`、`window_state_test`、`window_state_serialize_test` |
| 资源 | `asset_test`、`asset_bundle_test`、`dev_reload_test`、`dev_metrics_panel_test` |
| 内置命令面 | `fs_commands_test`、`fs_write_guard_test`（真源 `docs/fs-write-guard.md`）、`http_commands_test`、`shell_commands_test`、`shell_exec_test`（+`shell_test_common.h`） |
| 系统域 | `system_test`、`system_ui_test`、`secret_store_test`、`log_file_test`、`observability_test`、`crash_test`、`single_instance_test`、`autostart_test`、`file_association_test`、`file_drop_test`、`dialog_test`、`about_test`、`accessibility_test`、`clipboard_rich_test`、`hotkey_test`、`hotkey_combo_test`、`menu`→`standard_edit_menu_test`、`window_frameless_test`、`pdf_export_test`、`webview_eval_test`、`webview_user_data_test`、`resource_leak_test` |
| 工具链 | `cmdgen_test`、`cmdgen_phase2_test`、`icon_test`、`platform_stub_test` |
| 插件 | `plugin_test`、`plugin_host_test`、`plugin_host_reload/restart_test`、`plugin_install/manifest/signature_test`（fixture：`plugin_sample/bad_capability/crash/crash_once/reload.cpp`）→ 见 [07 §5](07-plugin-host.md) |
| 更新器（门控，默认不注册） | v2＝`updater/tests/` 24 项（新增用例的 `add_test` 实测范围 `CMakeLists.txt:428-578`，块 :381-581）＋契约 `release_chain_v2`（:612，块 :601-620，另需 `fns-sign`＋python3，缺 python3 时 :602-606 只告警）；归档＝11 项 `*_back`（:253-374，`relaunch_win_back` 仅 Windows）＋`e2e_update_back` → 见 [08 §6/§7/§10](08-updater.md)（2026-12-07·WP-11 后重测） |

### 1.2 平台专属测试

- **Cocoa `.mm`**（`CMakeLists.txt:1439-1470`）：`cocoa_quit_guard_test`、`cocoa_quit_threading_test`、`cocoa_window_lifetime_test`、`hotkey_cocoa_tap_test`。
- **Linux/GTK/Xvfb**（:1409-1437）：`gtk_window_lifetime_test`、`gtk_platform_lifetime_test`、`linux_session_removed_test`（`SKIP_RETURN_CODE 77` + `TIMEOUT 60`）。
- **Win32**（:1472-1508）：`win32_close_guard_test`、`win32_quit_threading_test`、`win32_window_lifetime_test`、`win32_file_drop_test`、`win32_file_drop_integration_test`。

判例提醒：`#if _WIN32` 隔离的文件在 mac 本机**不编译**——本地绿≠平台编译通过，推前需包含顺序/语法自检（见 CONTRIBUTING 与 CI 矩阵兜底）。

### 1.3 CLI 脚本驱动测试（`cmake -P`）

`scripts/test_cli_{templates,gen,build_errors,package_resources,release,release_exec,package}.cmake`，由 `CMakeLists.txt:1245-1301` 注册（形如 `cmake -DCLI=… -DOUT=… -P scripts/test_cli_*.cmake`；`cli_release_exec` 还额外要 `fns-sign` 目标在位，:1286-1294）。`cli_release_exec` 用 `.cmd`/PowerShell 桩模拟发布链（Windows 移植判例见记忆档，桩必须与产品同工具口径）。

### 1.4 e2e smoke（examples/ 双职：最小可运行 + 验收）

`fns_add_e2e_test()`（`CMakeLists.txt:1647-1663`）：env `FNS_STRICT_CSP=1`；Linux 追加 `WEBKIT_DISABLE_COMPOSITING_MODE=1`、`WEBKIT_DISABLE_DMABUF_RENDERER=1`；`LABELS "e2e;gui"`、`TIMEOUT 120`；**Windows 包 `e2e_guard` 启动器 + `SKIP_RETURN_CODE 77`**（无交互桌面变灰不变红，见 [06 §8](06-cli.md)）。三平台注册区 :1665-1745；仅 Windows 的样例/验收区 :1748-1804（`hello_window`、`system_smoke`、`leak_probe`、`fenestra_acceptance`）：

`webview_smoke`（WebView2 加载）、`ipc_smoke`（JS invoke→C++ 往返）、`generated_smoke`（生成命令→注册表→IPC）、`asset_smoke`（app:// 目录资源+子脚本）、`directory_smoke`（目录 URL 回退 index.html，另有 `concurrent_main.cpp`）、`not_found_smoke`（404.html 回退）、`multi_window_smoke`（双窗独立 IPC 桥）、`async_ipc_smoke`（Worker+AbortSignal+超时）、`session_end_smoke`、`update_smoke`（**v1 归档样例**：链 `fns_updater_back`，:1597-1599，只在 `FENESTRA_ENABLE_UPDATER_BACK=ON` 时编译，并以 `e2e_update_back` 注册，:1689-1691；v2 无 smoke 样例，只有 `updater/tests/` 单测＋`release_chain_v2` 契约，见 [08 §6/§7](08-updater.md)）、`system_smoke`、`hello_window`、`leak_probe`（句柄泄漏诊断 payload）、`system_showcase`（综合演示，含 frameless 可见面板供截图取证）。

### 1.5 泄漏与验收

- `e2e_webview_leak`（:1793-1796）、`e2e_cmd_plane_leak`（:1800-1803）——均在 `if(WIN32)` 区（:1748-1804）内；后者即 winhttp 句柄泄漏根修的回归判据（修复见 [04 §6](04-platform-layer.md) SharedSession）。
- Windows 真实桌面验收 harness：`scripts/acceptance_windows.ps1`（单例/deeplink、崩溃恢复、UIA、异步 IPC；`e2e_acceptance_windows` 由 `FENESTRA_ENABLE_ACCEPTANCE_TESTS`（默认 ON）门控，:1779-1790，`TIMEOUT 240`＋`SKIP_RETURN_CODE 77`；探针 `examples/acceptance/uia_probe_win32.cpp`；报告 `docs/acceptance-windows-report.md`）。

### 1.6 fuzz（`tests/fuzz/`）

- 共享夹具 `tests/fuzz/fuzz_harness.{h,cpp}`（`fuzz_harness.cpp` 共 134 行，四个检查函数 :24-106、`run_once` :110-132）：帧解码 `check_frame_decode`、Base64 规范化重编码回环 `check_text_channel`、`check_cmdgen_parse`、以及 #12 WP-A 新增的 `check_content_range`（:83-106，续传判定面）；判据"**任意输入不得崩溃/UB**"。夹具不链 `fns_http`：Content-Range 解析直接编入，避免把平台传输实现牵进 fuzz 目标（`CMakeLists.txt:153-154`）。
- 两入口：`fuzz_libfuzzer_main.cpp`（`fns_frame_fuzz`，`-fsanitize=fuzzer,address`，:188-196）与 `fuzz_replay_main.cpp`（`fns_frame_fuzz_replay`，种子回归面，:155-161，随常规测试三平台跑）。
- `tests/fuzz/seeds/` 实测 **32** 个种子：`frame_*` 11（坏长度/坏 magic/截断/尾字节/超大长度声明）、`b64_*` 8（pad/字符集/非规范化/空）、`cmdgen_*` 6（NUL/未闭合字符串/嵌套模板/属性未闭合/行拼接）、`range_*` 7（合法/全星号/反序/前导零/溢出/垃圾）。
- nightly 长跑见 [12](12-ci-release.md) `fuzz-nightly.yml`。

## 2. bench/（性能基准与历史回归判据）

- 指标（`bench/fns_bench.cpp`）：`startup_us`、`dispatch_ns`（10 万轮，:265-275）、`wire_ns`（2 万轮，:280-289）、`asset_ns`、`config_us`、`metrics_ns`、`rss_kb`、**对照通道 `ctrl_memcpy_ns`**（:201-205，同量纲 64 KiB 纯 memcpy，不经内核代码）。
- 绝对预算（:46-52）：startup 5000us、dispatch 5000ns、wire 50000ns、asset 20000ns、config 100us、metrics 1000ns、rss 102400kb；每项取中位数，超阈非零退出；`FNS_BENCH_NO_BUDGET=1` 全跳过、`FNS_BENCH_BUDGET=off` 仅告警（CI perf 用，拦截判据移交历史比值）。
- 历史判据（`scripts/bench_history.py` + `bench/history/history.jsonl`，格式见 `bench/history/README.md`）：与同平台最近 N（默认 10）条逐指标中值对比 ±30% 只告警（托管 runner 存在 15~18× 慢窗，绝对值不可信）；**拦截判据＝`asset_ns / ctrl_memcpy_ns` 归一化比值**超历史中值 ×(1+tolerance)，仅 `--block-regression` 时生效（CI 已开）；有效样本 <5 自动降级告警。设计：`docs/perf-gate-history-median.md`；判据逻辑自身有合同测试 `scripts/test_bench_history.py`。

## 3. scripts/ 质量闸门清单

| 脚本 | 职责 |
| ---- | ---- |
| `format.sh --check|--fix` | clang-format（`.venv-fmt` 固定 21.1.8，与 CI 同版本） |
| `check_line_limit.py` | 一方源码 500 行上限；vendored 与 `docs/evidence/` 豁免（违例修复走拆文件，不加 NOLINT） |
| `check_binary_size.py` | 产物体积预算门（默认 3 MiB；CI perf 传 3145728） |
| `check_docs_i18n_parity.py` | zh/en 文档对：include 序列逐条相等、双侧禁内联代码块（代码单源 `docs/_shared/snippets/`）、include 目标必须存在、H2 数/锚点集合相等、英文篇无 CJK 字符 |
| `gen_sbom.py` | 确定性 SBOM（vendored 依赖+许可证） |
| `bench_history.py` / `test_bench_history.py` | 基准历史判据 / 判据的合同测试 |
| `gen_release_manifest.py` | 发布清单 payload + 可选 fns-sign 信封（v2 单份 `manifest-feed.json`，schema 2／format `fns-v2`） |
| `test_release_chain_v2.cmake` | v2 发布链↔客户端契约脚本：真脚本产清单、真 `fns-sign` 签信封、真 v2 客户端读通＋四类必拒形态（由 `CMakeLists.txt:601-620` 注册为 `release_chain_v2`） |
| `sign_macos.sh` / `notarize_macos.sh` / `sign_windows.ps1` / `test_windows_signing.ps1` | 签名公证链 / 自签往返自测 |
| `package_appimage.sh` | linuxdeploy 打 AppImage（`--stage-only` 供 CI 校验） |
| `acceptance_windows.ps1` | Windows 真实桌面验收 |
| `test_cli_*.cmake` | CLI 行为断言（注册进 CTest） |

## 4. 文档与注释约定

- 用户文档在 `docs/`（mkdocs 站，中英对通过 snippets 单源化）；`docs/evidence/` 归档带日期真机证据（原件禁转码覆写）。
- 代码注释纪律（从现存代码归纳）：只写"为什么"——析构顺序、线程约束、降级理由、判例编号（狗粮 #N / issue #N）都在注释里；新增第一方文件 ≤500 行。
- 提交前自查清单见 `CONTRIBUTING.md`；生成物改动必须随 `--check` 双绿（`examples/commands.h`→`generated/`、`examples/demo_commands.h`→`generated/demo/`）。
