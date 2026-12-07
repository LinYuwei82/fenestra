# Fenestra

[![CI](https://github.com/LinYuwei82/fenestra/actions/workflows/ci.yml/badge.svg)](https://github.com/LinYuwei82/fenestra/actions/workflows/ci.yml)
[![License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**English**: [README.md](README.md) —— 英文落地页（仅作入口，能力口径仍以本页与 `docs/` 中文页为准）。

Fenestra 是一个参照 Tauri 思路、用 **C++23** 实现的桌面应用框架。核心与后端逻辑用 C++ 编写，前端可使用任意能编译为 HTML / JavaScript / CSS 的技术栈；运行时复用系统 WebView，追求极致的轻量与性能。

本仓库是**可编译的完整实现**，包含：

- **内核与平台后端**：窗口、WebView、IPC、资源协议、CSP、单实例、崩溃恢复与系统集成，覆盖 Windows（WebView2）、macOS（WKWebView）与 Linux（WebKitGTK）。
- **命令网关与绑定生成器**：解析带注解的 C++ 声明，生成后端命令注册表与前端 TypeScript 类型绑定；生成器自带词法 / AST 解析，不依赖 libclang。
- **工程 CLI（`fns`）**：`init / embed / gen bindings / icon / build / dev`，生成物已入库，开箱即可构建应用。
- **可选扩展**：独立进程插件宿主、自动更新模块，以及打包、签名与发布脚本。自动更新默认走 **Simple 档**（HTTPS＋SHA-512＋包体操作系统签名，零凭据，兼容 electron 发布链）；清单本身的 Ed25519 防篡改／防重放是选装的 **High 档**。发布侧同档对齐＝`fns release` 的 `trust_tier = "simple"` 且不配 `secret_key_ref` ⇒ 零凭据裸清单发布（缺省仍要求凭据，见「一条龙入口」）。

> 默认构建编译内核与平台层，并产出独立的插件宿主可执行文件；更新模块等按 CMake 选项启用。

## 特性

- **C++23**：`std::expected`、`std::span`、`std::string_view` 等现代设施，热路径不依赖异常控制流。
- **紧凑帧协议**：20 字节定长头 + 方法名 + 载荷，全部小端，单帧上限 64 MiB。
- **二进制 IPC 通路**：内核桥直接收发二进制帧，经 Base64 文本承载于 WebView 消息通道；前端用内置 `window.__fns.invoke/onEvent` 封装。
- **异步 IPC**：命令默认进入固定大小线程池（`ipc_workers`，0 表示按硬件并发度取 2..8），前端 Promise 支持 `AbortSignal`；`sync_ok = true` 的内存级快命令可留在 IPC/UI 线程同步执行；`Cancel` 帧与超时统一走 `Pending → Running → Responded/Failed/Cancelled/TimedOut` 状态机，晚到结果丢弃；`serial = true` 让同名命令串行执行，排队中的串行任务同样受 `timeout_ms` 约束，超时/取消会摘出等待队列并释放串行许可；错误码经 Error 帧完整回传，`cancelled`/`timed_out` 分别映射为 `AbortError`/`TimeoutError`，其余为带 `code` 的 `Error`；能力拒绝等带修复指引的失败以 `{"code","detail"}` JSON 信封回传，`detail` 遵循"发生了什么 + 具体哪个值 + 改哪个配置字段"三要素（`Diagnostic` 统一产出）。
- **结构化错误**：统一错误码，解码失败返回 `std::expected<FrameView, Error>`。
- **绑定生成**：C++ 类型映射到 TypeScript，自动生成接口与调用签名；标量参数直接生成适配，struct 返回值与 64 位整型由生成器聚合序列化（参数侧复杂类型仍需补 `Codec::from`）；生成绑定对非 string 返回值自动 `JSON.parse`，client 的 `invoke` 本身仍透传原始文本。生成的函数依赖 npm 包 [`@fenestra-js/client`](https://www.npmjs.com/package/@fenestra-js/client)（纯 JS + 类型声明，无原生绑定）。
- **确定性生成**：输出排序稳定、无时间戳；`--check` 可检测生成物漂移。
- **安全与事件**：`CapabilityPolicy` 默认拒绝能力授权，`EventBus` 提供主题订阅与事件回传。
- **内置文件系统命令集**：`fs.read` / `fs.write` / `fs.write_atomic` / `fs.stat` / `fs.list` 白名单命令（`FsOptions::roots` 路径边界 + 读写上限），capability 与命令同名接入 `CapabilityPolicy`，默认拒绝。`fs.stat` 仅做单路径存在性/类型/大小/mtime 查询，不具备目录枚举权；`fs.write_atomic` 走临时文件 + rename 原子替换。
- **资源协议**：`app://` 自定义协议经 WebView2 拦截，由目录或内存资源提供者应答；目录式 URL（`/xiaotu/`）自动回退到 `index.html`，MIME 按扩展名或目录推断；资源未命中时回退到站点自带的 `404.html`；拒绝绝对路径与 `..` 越界。
- **导航拦截**：`http(s)` 外链与 `mailto:`/`tel:` 默认交给系统浏览器打开，不顶掉应用界面；`target="_blank"`/`window.open` 走 `NewWindowRequested`，外链交给系统浏览器、其余拦截；`app://`、`about:`、`blob:`、`data:`、`file:` 与回环开发地址（`127.0.0.1`/`localhost`/`[::1]`）留在应用内。资源回退到站点 `404.html` 时，Windows 会把 HTTP 404 的 `NavigationCompleted.IsSuccess=false` 修正为成功，页面已渲染不会被误判为加载失败。
- **多窗口与单实例**：`Runtime::create_window` 追加独立 WebView/IPC 桥；`RuntimeConfig::single_instance_id` 非空时启用单实例，Windows 用命名互斥体 + 命名管道，POSIX（Linux/macOS）用临时目录文件锁 + UNIX 域套接字。从实例把 `startup_args` 转发后应直接退出 0（`initialize` 返回 false 且不建窗口），主实例按 `activate_on_forward` 激活主窗口并发布 `instance.forwarded`（参数 JSON 数组）与 `deep_link.opened`（原始 URL）；`deep_link_scheme` 非空时启动参数与转发参数都会解析。运行期深链接仅 macOS 通过 `enable_deep_link_events()`（AppleEvent）推送，Windows/Linux 返回 `NotSupported`，依赖二次启动命令行转发；文件打开同理：macOS 通过 `enable_file_open_events()` 接收 `kAEOpenDocuments` 并发布 `file.opened`（路径 JSON 数组），启动早期路径可用 `take_pending_documents()` 补齐，Windows/Linux 依赖单实例转发 `startup_args`；`focus_window` 与父子/模态层级（Windows/GTK 原生，macOS 用 sheet）。
- **开发态热更新**：`fns dev` 默认启动内置 Vite（绑定 127.0.0.1，HMR）；`--no-vite` 回退到 `DevReloader` 资源目录指纹轮询。开发态 CSP 仅对回环地址放宽，`--strict-csp` / `FNS_STRICT_CSP=1` 强制生产策略。
- **安全加固**：默认 CSP（同源脚本、禁对象嵌入与框架嵌套）自动注入 app:// 的 HTML 资源；外部接口通过 `RuntimeConfig::allowed_connect_origins` 显式放行，默认保持严格；CI 端到端测试固定严格模式。
- **可观测性与崩溃恢复**：结构化日志（JSON Lines，`install_file_log_sink` 支持按大小滚动、保留历史文件）、进程级指标、开发态指标浮层（`RuntimeConfig::dev_metrics_panel`）与跨平台崩溃报告。诊断事件统一走 `Diagnostic`（三要素：现象 + 值 + 修复字段），事件名与字段约定为 `navigation.intercepted` / `csp.violated` / `asset.miss`，字段 `{url, reason, hint}`，`reason` 用枚举字符串（`external_scheme` / `blocked_by_policy` / `fallback_404` / `not_found` / `renderer_console`）。平台覆盖：`asset.miss` 与 `navigation.intercepted` 三平台可用；`csp.violated` 在 WebView2 与 WKWebView 经文档创建时注入的 `securitypolicyviolation` 监听采集（`reason=blocked_by_policy`，违规指令进入 hint），WebKitGTK < 2.44 走渲染进程安全类 console 消息（按文本过滤，`reason=renderer_console`；2.40 弃用、2.44 已移除该 API），WebKitGTK >= 2.44 无可用钩子，留空不伪造。能力拒绝的 Error 帧带 `{"code","detail"}` 修复指引。`crash_handler_enabled` 默认开启，`crash_dump_dir` 指定报告目录（为空时只写 stderr），`crash_app_id`（默认 `fenestra`，置空禁用）与 `crash_app_version` 写入报告；报告名为 `crash-<app_id>-<pid>.json`，Windows 额外生成 `.dmp` minidump。重启后 `Runtime::last_crash()` 返回最近一条记录并发布 `crash.recovered`。渲染进程崩溃由 `webview.crashed`（窗口索引）上报，`webview_auto_restart` / `webview_max_restarts` 控制自动重建与上限；WebView2 环境改为进程级共享，重建时先摘除事件处理器与 `app://` 资源过滤器再关闭控制器，避免句柄与 `msedgewebview2` 子进程泄漏。
- **配置 / 状态 / 国际化**：`Fenestra.toml` 声明式配置（窗口、安全、单实例与深链接、崩溃报告、运行时调优、权限、打包、更新、插件、宿主，校验失败给出行号；`apply_runtime_options` 只应用窗口/安全/实例/崩溃/运行时及标识、WebView 目录等字段，权限、更新、插件等需另行接线）、原子写入的键值状态、带回退链的翻译表；重型数据可选用 `FENESTRA_ENABLE_SQLITE=ON` 接入 SQLite（`Database` 接口，未启用或缺少 SQLite3 时优雅降级）。
- **扩展机制**：稳定 C ABI 的动态库插件，加载时校验 ABI 版本并注册命令。
- **打包与签名**：CPack（ZIP/TGZ，可选 WIX/DMG/DEB）；`fns icon` 从一张源图产出多尺寸 `.ico`/`.icns`/PNG 集；Linux 可选 `FENESTRA_ENABLE_APPIMAGE=ON` 生成 `appimage` 目标（需 linuxdeploy，打包 `fns` CLI 为 `Fenestra-x86_64.AppImage`，无 FUSE 环境可设 `APPIMAGE_EXTRACT_AND_RUN=1`）；`fns-sign` 提供 Ed25519 清单签名/校验。
- **系统集成**：托盘图标、应用菜单栏、系统通知、剪贴板、打印、文件拖放开关、文件对话框与深链接协议注册（`TrayIcon` / `Runtime::set_menu_bar` / `Runtime::notify` / `set_clipboard_text` / `print_page` / `show_file_dialog` / `WebView::set_file_drop_enabled` / `register_protocol`；文件对话框覆盖打开/多选/保存/选目录，回调在平台 UI 线程恰触发一次；文件关联与协议注册默认 dry-run 生成计划，Windows 写 HKCU，Linux 写 desktop 文件并调用 xdg-mime，macOS 需在 Info.plist 声明）。深链接启动参数由 `deep_link_from_arguments` 解析；macOS 运行期经 AppleEvent 推送（`Runtime::enable_deep_link_events`），Windows/Linux 依赖转发到已运行实例的命令行并如实返回 `NotSupported`。
- **退出与会话结束**：`RuntimeConfig::quit_guard` 提供框架级未保存确认（macOS Cmd+Q / 菜单「退出」/ Dock；Windows 可取消的 `WM_QUERYENDSESSION`），注册 `quit_guard.save` 后为「保存 / 不保存 / 取消」三选一，未注册时明确降级为二选一；`window.close_requested` 覆盖三平台普通窗口关闭，系统会话结束统一发布 `app.session_end`（`query` / `end` 两阶段，字段 `phase / reason / source / cancelable / critical / proceeding`）。**能拦住的只有 Windows 可取消的 Query 阶段**（存在脏窗口且 `guard_session_end` 开启时同步否决；`ENDSESSION_CRITICAL` 除外）；`WM_ENDSESSION`、Linux 的 GTK query-end / logind / SIGTERM 都只能按 End 通知，注册了 `quit_guard.save` 时框架在 End(proceeding=true) 同步落盘，也仍可能被系统终止，不能承诺取消关机或登出。前端 `onEvent` 是异步 IPC，不能作为关机前写完的保证。
- **无障碍**：`AccessibilityOptions` 设置窗口/WebView 可访问名称、角色与 WebView Tab 焦点循环；`forward_accessibility_preferences` 默认开启，约 1 秒轮询屏幕阅读器/高对比度/减少动画偏好，注入 `window.__fnsAccessibility` 与 `data-fns-*`，变化时发布 `accessibility.changed`。能力按平台如实降级：Win32 以窗口标题作为可访问名称，对话框/警告框角色与菜单独立名称不可设置（`menu_accessible_names = false`）；macOS 用 `NSAccessibilitySubrole` 表达对话框/警告框；Linux 通过 ATK 设置角色，`Application` 角色不支持。可用 `accessibility_support()` 查询后再决定降级路径。
- **系统钥匙串**：`Runtime::set_secret` / `secret` / `delete_secret` 按 service/account 存取凭据；Windows 凭据管理器、macOS Keychain 与 Linux libsecret 原生实现（libsecret 缺失时自动降级为不支持）。
- **多显示器**：`list_monitors()` 返回显示器几何与主屏标记，Windows / macOS / Linux 均提供原生枚举。
- **工程约束**：细粒度模块、无上帝对象，新增/修改的第一方源文件应满足 ≤ 500 行；当前基线仍有少量历史超限文件，运行 `python scripts/check_line_limit.py` 可查看完整清单。

## 文档

- [文档站](https://linyuwei82.github.io/fenestra/) —— 下列文档的在线版本（推送到 main 自动构建发布）。
- [上手教程](docs/getting-started.md) —— 从环境准备、`fns init`、第一个命令到热更新与打包的完整流程。
- [贡献指南](CONTRIBUTING.md) —— 开发环境、提交前自查清单与提交约定。
- [API 参考（Markdown）](docs/api.md) —— 按头文件整理的公开接口、生命周期与线程约束。
- [迁移与升级指南](docs/migration.md) —— 旧 CLI / 模板 / 更新渠道的升级步骤与检查清单。
- [能力矩阵](docs/capability-matrix.md) —— 框架能力与三个真实应用的采纳/证据对照，含平台边界。
- **English documentation** —— 英文落地页 [README.md](README.md)（仓库首页，翻根后为英文）；英文副本入口：[Getting Started](docs/en/getting-started.md) · [Capability Matrix](docs/en/capability-matrix.md) · [API Reference](docs/en/api.md)。三篇均为对应中文页的英文副本，状态口径与证据回指中文页，不新增能力声明（在线版见 [文档站](https://linyuwei82.github.io/fenestra/)）。
- [故障排查](docs/troubleshooting.md) —— 构建、平台与运行时问题的定位步骤。
- [技术方案（HTML）](docs/cpp-desktop-framework.html) —— 架构、IPC、命令生成、性能与自动更新设计；下载后用浏览器打开。
- [插件独立进程宿主](docs/plugin-host.md) —— ABI 边界、宿主协议、进程创建、崩溃隔离与阶段拆解。

## 五分钟上手

前置：CMake ≥ 3.28 与支持 C++23 的编译器（Windows: VS 2022；macOS: Xcode Command Line Tools；Linux: GCC 13 / Clang）。构建应用时 `fns embed` / `fns build` 默认用 zstd 压缩内嵌资源，需安装 zstd 并让 CMake 找到它（见下文“zstd（默认资源压缩）”）。

macOS / Linux：

```bash
git clone https://github.com/LinYuwei82/fenestra.git
cd fenestra
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel

export FENESTRA_ROOT="$PWD"    # 应用构建时用它定位框架仓库
./build/fns init hello-fns
./build/fns dev --dir hello-fns
```

Windows（PowerShell）：

```powershell
git clone https://github.com/LinYuwei82/fenestra.git
cd fenestra
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release

$env:FENESTRA_ROOT = "$PWD"
.\build\Release\fns.exe init hello-fns
.\build\Release\fns.exe dev --dir hello-fns
```

`fns init` 生成的应用自带一个开箱可调用的 C++ 命令（`src/commands.cpp` 的 `greet`，前端经 `window.__fns.invoke("greet", ...)` 调用，窗口里显示 C++ 返回的问候）。`fns dev` 对带前端工程的模板自动启动 Vite 热更新（127.0.0.1:5173）；`plain` 模板直接内嵌资源运行。命令的增改、绑定生成与打包的完整流程见 [上手教程](docs/getting-started.md)。

自动更新是同一条路上的下一步：构建时加 `-DFENESTRA_ENABLE_UPDATER=ON`，配置里给 `feed_url` / `product` / `current_version` 三格就能检查与下载——**默认 Simple 档不配任何密钥**，清单就是发布产物旁边的一份裸 JSON（与 electron-updater 的 `latest` 同形，`files[]` 多产物），也可以**直接指向 electron-builder 产出的 `latest.yml`**（`make_electron_feed_source`，见下文「直接吃 electron 的 latest.yml」），安全水位与 electron-updater 持平；需要清单本身也防篡改再登记 Ed25519 公钥并显式改 `SecurityLevel::High`。完整接法、三档安装策略与平台边界见下文[自动更新（可选模块）](#自动更新可选模块)。

### zstd（默认资源压缩）

构建应用默认走 zstd 压缩路径，需要 zstd 头文件与静态库。CMake 用 `find_path(zstd.h)` + `find_library(NAMES zstd zstd_static)` 探测，可用 `CMAKE_PREFIX_PATH` 指向安装前缀；找不到时 configure 会打印 `zstd not found; fns embed/build default --compress=zstd will fail...`。

缺少 zstd 时默认路径会**直接失败**，不会静默生成未压缩资源：

```text
fns: 默认 --compress=zstd 但本构建未链接 zstd。修复：安装 zstd 后重新构建 fns；或显式传 --compress=none / --no-compress（仅本地调试，发布与 CI 禁用）。
error: 嵌入资产含 zstd 压缩条目，但本构建未启用 zstd（运行时会全部 404）...
```

安装方式：macOS `brew install zstd`；Debian/Ubuntu `sudo apt install libzstd-dev`。Windows 用官方源码或发行包安装后，把安装前缀加入 `CMAKE_PREFIX_PATH`（需含 `include/zstd.h`、`lib/zstd_static.lib`），并把 `bin` 加入 `PATH`。H255（VS 2022）实测步骤：

```powershell
# 源码构建并安装到固定前缀（也可直接用官方 Windows zip）
# H255 前置：call vcvars64.bat；zstd 源码目录为 zstd-1.5.6
cmake -S zstd-1.5.6 -B zstd-build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DZSTD_BUILD_PROGRAMS=ON -DZSTD_BUILD_STATIC=ON -DZSTD_BUILD_SHARED=OFF
cmake --build zstd-build --parallel
cmake --install zstd-build --prefix C:\Users\lin\Projects\zstd-install

[Environment]::SetEnvironmentVariable('CMAKE_PREFIX_PATH', 'C:\Users\lin\Projects\zstd-install', 'User')
$userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
[Environment]::SetEnvironmentVariable('Path', "$userPath;C:\Users\lin\Projects\zstd-install\bin", 'User')

# 新开终端验证
zstd --version   # *** Zstandard CLI (64-bit) v1.5.6, by Yann Collet ***
```

本地临时不想装 zstd 时，可显式 `fns build --dir <app> --compress=none`（或 `fns embed ... --compress=none`）；该产物仅供本地调试，**不要提交**。

## 目录结构

```
fenestra/
├─ include/fns/kernel/     # 内核对外接口（纯头文件：app/window/webview/ipc/command/event/security/asset）
├─ include/fns/ipc/        # 帧类型、错误码、编解码与 Base64 承载
├─ include/fns/frontend/   # 前端 IPC 客户端 JS（帧编解码 + invoke/onEvent 封装）
├─ src/kernel/             # 内核实现：Runtime/App 生命周期、命令执行、配置与系统集成
├─ src/ipc/                # 编解码实现
├─ src/platform/           # 平台后端：win32/webview2、cocoa/wkwebview、x11/webkitgtk（缺失依赖时回退占位）
├─ third_party/webview2/   # WebView2 SDK x64 最小集（头文件 + loader，BSD-3-Clause）
├─ tools/cmdgen/           # 生成器：词法、AST、解析、遍历、类型校验、发射、CLI
├─ tools/cli/              # fns CLI：init / embed / build / dev
├─ bench/                  # 性能基准（启动、分发、帧往返、常驻内存）与历史曲线
├─ crypto/                 # 中立 Ed25519 验签层（含 vendored TweetNaCl，供内核与更新模块共用）
├─ updater/                # v2 自动更新模块（默认不编译，见 docs/updater-v2-rebuild-plan.md）
├─ updater-back/           # 备用档：v1 自动更新模块（默认不编译，仅作回退位）
├─ docs/                   # 技术方案文档及其资源（_shared / assets）
├─ scripts/                # 质量闸门、性能基准、签名公证、打包与验收脚本
├─ tests/                  # 帧编解码、生成器、内核头文件、平台与生命周期测试
├─ examples/commands.h     # 生成器示例输入
├─ examples/webview_smoke/ # Windows WebView2 加载验收样例
├─ examples/ipc_smoke/     # Windows JS invoke → C++ 命令往返验收样例
├─ examples/demo_commands.h/.cpp  # 生成器可编译 demo 命令
├─ examples/generated_smoke/      # 生成命令 → 注册表 → IPC 端到端样例
├─ examples/asset_smoke/          # app:// 文档与子资源加载验收样例
├─ examples/multi_window_smoke/   # 双窗口独立 IPC 桥与多 WebView 验收样例
├─ examples/directory_smoke/      # 目录式 URL 回退 index.html 与 MIME 验收样例
├─ examples/not_found_smoke/      # 资源未命中回退站点 404.html 验收样例
├─ examples/async_ipc_smoke/      # Worker 异步命令 + AbortSignal 取消 + 超时验收样例
├─ packages/fenestra-client/      # npm 前端 API 包（纯类型 + window.__fns 薄封装）
├─ examples/update_smoke/         # 页面触发更新检查→下载校验的端到端样例（当前仍接 v1 归档档）
├─ examples/session_end_smoke/    # 会话结束（关机/注销/SIGTERM）事件与同步落盘验收样例
├─ generated/              # 已入库的生成物（*.gen.*）
├─ .clang-format / .clang-tidy
├─ .github/workflows/ci.yml / release.yml
├─ CMakeLists.txt
└─ LICENSE
```

## 工程 CLI（fns）

> 下文以 Windows 路径为例；macOS / Linux 的单配置构建中二进制位于 `build/fns`（独立生成器入口为 `build/fns-gen`）。

```powershell
build\Release\fns.exe init  my-app                        # 原生 HTML/JS 模板
build\Release\fns.exe init  my-app --template vue         # Vue 3 + Vite
build\Release\fns.exe init  my-app --template react       # React + Vite
build\Release\fns.exe init  my-app --template vanilla-ts  # Vite + TypeScript
build\Release\fns.exe init  my-app --template vue-ts      # Vue 3 + TypeScript
build\Release\fns.exe init  my-app --template react-ts    # React + TypeScript
build\Release\fns.exe init  my-app --template svelte      # Svelte 5 + Vite
build\Release\fns.exe init  my-app --template solid       # Solid + Vite
build\Release\fns.exe embed frontend generated\assets.gen.cpp
build\Release\fns.exe gen bindings src\commands.h generated --ts-out frontend\src\generated
                                                              # 注册表进 generated/，前端绑定进 frontend/
build\Release\fns.exe icon  assets\icon.png build\icons       # icon.ico + icon.icns + 多尺寸 PNG
build\Release\fns.exe build --dir my-app    # 嵌入资源并构建（有 frontend/dist 时优先嵌入，需要 FENESTRA_ROOT）
build\Release\fns.exe dev   --dir my-app    # 启动内置 Vite（127.0.0.1:5173，HMR）并运行应用
```

`fns icon` 只读一张源图（PNG/JPEG 等 stb 支持的格式），输出：

- `icon.ico`：16/24/32/48/64/128/256 多尺寸（PNG 负载）；
- `icon.icns`：16/32/64/128/256/512/1024（`icp4..ic10`）；
- `png/icon-<size>.png`：16–1024 共 8 个尺寸。

框架模板生成 Vite 工程（`base: "./"`），执行 `npm install && npm run build` 产出 `frontend/dist`
后再用 `fns build` 嵌入；原生模板可直接 `fns build`。

`fns dev` 的默认行为：

- 在 `frontend/` 下以 `--host 127.0.0.1 --strictPort` 启动 `npm run dev`，等待端口就绪后注入 `FNS_DEV_SERVER_URL` 加载 Vite 页面，退出时终止开发服务器。
- `--port <n>` 改端口；`--no-vite` 回退到开发目录资源 + 指纹热更新（`FNS_DEV_ASSETS` / `FNS_DEV_RELOAD`）。
- **绑定地址硬性限制**：只接受 `127.0.0.1` / `localhost`，`--host 0.0.0.0` 或任意非回环地址直接报错退出；生成的 `vite.config.js` 同样写死 `server.host = "127.0.0.1"`，避免把开发服务器暴露到局域网。
- **CSP**：生产与 `app://` 资源默认使用严格策略；开发态仅当页面来自回环地址时改用 `kDevLoopbackCsp`（放行本机 HMR 的模块与 WebSocket）。`--strict-csp`（或环境变量 `FNS_STRICT_CSP=1`）强制始终使用生产策略；CI 的全部端到端测试固定设置该变量。需要访问受信任外部接口时，通过 `config.allowed_connect_origins` 显式加入精确 origin（如 `https://api.example.com`），只追加到 `connect-src`，非法项被忽略。

- **单文件构建**：`embed` 把 `frontend/` 下所有文件生成 C++ 资源表与清单（逻辑路径、原始/存储大小、压缩方式），
  默认用 zstd 压缩（发布/CI 固定走默认路径；仅本地调试可显式 `--compress=none` 或
  `--no-compress`；压缩反而变大时自动回退原样），应用通过
  `config.asset_provider = fns::gen::make_embedded_assets()` 内置加载，无需随附资源目录。
- **开发态**：设置环境变量 `FNS_DEV_ASSETS=<frontend 目录>` 后，运行时改用目录资源，前端改动无需重新嵌入。

## 性能基准

```powershell
cmake -S . -B build-bench -DFENESTRA_ENABLE_BENCH=ON
cmake --build build-bench --config Release
build-bench\Release\fns_bench.exe
python scripts\check_binary_size.py build-bench\Release\fns_bench.exe
```

基准输出内核启动（`startup_us`）、命令分发（`dispatch_ns`）、帧文本往返（`wire_ns`）、资源读取（`asset_ns`）、配置解析（`config_us`）、指标写入（`metrics_ns`）、常驻内存（`rss_kb`）与对照 memcpy（`ctrl_memcpy_ns`，不经内核代码的 64 KiB 纯拷贝）；
每项重复采样取中位数以降低共享 CI 抖动，超过预算返回非零；`FNS_BENCH_NO_BUDGET=1` 全跳过判定，`FNS_BENCH_BUDGET=off` 超阈仅告警（CI `perf` 任务用，拦截判据移交历史比值）。CI 的 `perf` 任务在 Windows/Ubuntu 上执行并附带 3 MB 体积预算。

### 历史曲线与回归判据

`scripts/bench_history.py` 把每次结果追加到 `bench/history/history.jsonl`（按平台分组），并与同平台最近 N 条（默认 10）逐指标中值对比：

```powershell
build-bench\Release\fns_bench.exe | Tee-Object bench.log
python scripts\bench_history.py --log bench.log --history bench\history\history.jsonl `
  --platform windows --commit local --tolerance 0.30 --baseline-window 10 --block-regression
```

托管 runner 存在池级整体变慢窗口（实测最高 15~18× 基线），绝对指标超容忍只标 ⚠️ 告警；**拦截判据＝`asset_ns / ctrl_memcpy_ns` 归一化比值**超历史中值 ×(1+tolerance)——慢窗等比放大两通道自动豁免，真实内核回归只放大 asset。比值仅在显式传入 `--block-regression` 时拦截（CI 已开启），且有效样本 <5（对照通道换代窗口）自动降级为仅告警。CI 从 `bench-history` 分支恢复历史，`bench-history` 任务汇总 artifact 并推回专用分支；格式与阈值详见 `bench/history/README.md` 与 `docs/perf-gate-history-median.md`。

## 内核能力速览

| 头文件 | 能力 |
| ---- | ---- |
| `fns/kernel/runtime.h` | 组合根、多窗口、资源与 CSP 装配、开发态热更新开关 |
| `fns/kernel/single_instance.h` | 单实例守卫与命令行转发（Windows 命名互斥体/管道，POSIX 文件锁/UNIX 域套接字） |
| `fns/kernel/csp.h` | 默认 CSP、`app://` 本地源校验、HTML meta 注入 |
| `fns/kernel/config.h` / `config_binding.h` | `Fenestra.toml` 声明式配置（app/window/build/security/permissions/package/update/plugins/host/instance/crash/runtime，带行号校验）与 RuntimeConfig 绑定 |
| `fns/kernel/state.h` | JSON 键值状态，临时文件原子替换 |
| `fns/kernel/i18n.h` | 翻译表与回退链 |
| `fns/kernel/plugin.h` | 动态库插件（稳定 C ABI，`FNS_PLUGIN_EXPORT`） |
| `fns/kernel/plugin_host.h` | 独立进程插件宿主：握手、代理命令、崩溃隔离与重建降级（`fns_plugin_host`） |
| `fns/kernel/log.h` / `metrics.h` | JSON Lines 日志、进程级计数器与 gauge |
| `fns/kernel/crash.h` | 未处理异常/致命信号报告（`crash-<app>-<pid>.json`；Windows 额外生成 `.dmp`） |
| `fns/kernel/system.h` | 平台名、系统语言/深浅色、深链接解析、变化轮询与显示器枚举 |
| `fns/kernel/accessibility.h` | 可访问名称/角色、系统辅助功能偏好（屏幕阅读器/高对比度/减少动画）、WebView Tab 焦点循环 |
| `fns/kernel/menu.h` | 平台无关菜单模型、构建器与结构校验 |
| `fns/kernel/tray.h` | 托盘图标显示/隐藏、提示、右键菜单与激活回调 |
| `fns/kernel/notification.h` | 系统通知内容校验 |
| `fns/kernel/dialog.h` | 文件对话框选项校验与结果契约（打开/多选/保存/选目录） |
| `fns/kernel/file_association.h` | 文件关联计划、注册/注销（默认 dry-run） |
| `fns/kernel/secret_store.h` | 系统钥匙串条目校验（service/account/secret） |

## 质量闸门

- **warnings-as-errors**：MSVC `/W4 /WX`，其他编译器 `-Wall -Wextra -Werror`。
- **格式与静态检查**：`.clang-format` / `.clang-tidy`，CI 的 `quality` 任务执行。
- **供应链**：`scripts/gen_sbom.py` 生成确定性依赖清单（含许可证文件），随 `quality` 任务产出。
- **单文件 500 行**：`python scripts/check_line_limit.py`（第三方 vendored 代码豁免）。
- **三平台矩阵**：CI 在 Windows / Ubuntu / macOS 上配置、构建并运行测试。

## 构建

依赖：CMake ≥ 3.28、支持 C++23 的 MSVC（或等价工具链）。Windows 下推荐使用 Visual Studio 生成器：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

Windows 的 WebView2 运行时是系统依赖（Windows 10/11 通常已预装）；SDK 头文件与 x64 `WebView2Loader.dll` 已 vendored 在 `third_party/webview2/`，无需额外安装。仓库内示例目标和当前 `fns init` 生成的新工程都会调用 `fns_copy_webview2_loader` 与 `fns_make_gui_app`。手动通过 `add_subdirectory` 接入的外部应用不会因链接 `fns_platform` 自动执行这两步，需自行调用；旧脚手架项目可按[上手教程](docs/getting-started.md)升级。

macOS 使用系统自带的 Cocoa/WKWebView，只需 Xcode Command Line Tools。Linux 需要 GTK3 与 WebKitGTK 开发包；未安装时自动回退到占位后端，仍可构建：

```bash
sudo apt-get install -y libgtk-3-dev libwebkit2gtk-4.1-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel
```

WebView2 加载验收样例：

```powershell
build\Release\webview_smoke.exe   # 数秒内输出 webview_smoke: OK 并退出
build\Release\ipc_smoke.exe       # JS invoke 往返，数秒内输出 ipc_smoke: OK 并退出
build\Release\generated_smoke.exe # 生成命令 → 注册表 → IPC，数秒内输出 generated_smoke: OK
build\Release\asset_smoke.exe     # app:// 加载目录资源与子脚本，数秒内输出 asset_smoke: OK
```

## 工具链与可复现构建

CI 使用固定镜像与固定工具版本，避免浮动升级造成构建漂移：

| 平台 | Runner 镜像 | 主要工具链 |
| ---- | ---- | ---- |
| Windows | `windows-2022` | MSVC 19.4x（VS 17 2022，x64） |
| Linux | `ubuntu-24.04` | GCC 13 + WebKitGTK 4.1 |
| macOS | `macos-latest` | AppleClang + WKWebView（GitHub 托管镜像；该仓库不支持显式 `macos-14` 标签） |
| 质量任务 | `ubuntu-26.04` | `clang-format 21.1.8`（pip 固定）/ `clang-tidy`（Ubuntu 24.04 的 clang-tidy 18 无法解析 C++23 `<expected>`） |

本地格式化环境与 CI 保持同一版本，脚本会自动优先使用 `.venv-fmt`：

```bash
python3 -m venv .venv-fmt
.venv-fmt/bin/pip install clang-format==21.1.8
bash scripts/format.sh --check   # 自动修复用 --fix
```

升级上表任一版本都视为可复现性变更，需同步修改 `.github/workflows/ci.yml` 与本表。

配置期默认开启 `FENESTRA_REPRODUCIBLE=ON`：MSVC 追加 `/Brepro`，GCC/Clang 追加 `-ffile-prefix-map` 系列参数（Linux 额外使用内容哈希 build-id）。CI 会把 `SOURCE_DATE_EPOCH` 固定为当前提交时间，供归档与打包工具生成稳定时间戳。

`CMakePresets.json` 提供与 CI 对齐的构建预设：

```bash
cmake --preset ci-linux          # 或 ci-windows / ci-macos / ci-windows-pack
cmake --build --preset ci-linux
```

关闭可复现选项（仅用于排查）时传 `-DFENESTRA_REPRODUCIBLE=OFF`。

## 发布与代码签名

签名流程采用「凭据就绪即生效」：CI 从仓库 Secrets 读取证书，缺失时跳过签名并在产物名与步骤摘要中标注 `unsigned`，发布流程不会因此失败。

### Windows（可选）

需要两个 Secrets：

| Secret | 内容 |
| ---- | ---- |
| `FNS_SIGN_PFX_BASE64` | 代码签名证书 `.pfx` 的 Base64 文本 |
| `FNS_SIGN_PFX_PASSWORD` | 导出 PFX 时设置的密码 |

```powershell
# 生成 Base64（PowerShell）
[Convert]::ToBase64String([IO.File]::ReadAllBytes("certificate.pfx")) | Set-Clipboard
```

CI 打包步骤调用 `scripts/sign_windows.ps1` 对 `build-pack/Release` 下的 `.exe/.dll` 执行 `signtool sign /fd SHA256`（带时间戳）；缺少上述 Secrets 时输出 `FNS_SIGNING_STATUS=unsigned`，ZIP 重命名为 `*-unsigned.zip`。凭据与密码只存在于 CI Secrets，不进入仓库。

本地验证签名链路（自签名证书，不接触真实凭据）：

```powershell
./scripts/test_windows_signing.ps1 -Binary build-pack/Release/fns.exe
```

脚本会创建临时 Code Signing 证书、导出 PFX、签名二进制副本、校验签名者指纹并清理证书与临时文件。自签名根不在受信任存储中，`Get-AuthenticodeSignature` 的 `Status` 通常为 `UnknownError`，只要签名者指纹匹配即视为链路可用。

### macOS（可选）

签名证书与公证凭据同样通过 Secrets 注入：

| Secret | 内容 |
| ---- | ---- |
| `FNS_MACOS_SIGN_P12_BASE64` | 含 Developer ID Application 证书与私钥的 `.p12` Base64 |
| `FNS_MACOS_SIGN_P12_PASSWORD` | 导入 p12 的密码 |
| `FNS_MACOS_SIGN_IDENTITY` | 可选，指定完整证书名；缺省自动探测 |
| `FNS_NOTARY_APPLE_ID` | Apple ID |
| `FNS_NOTARY_PASSWORD` | App-Specific Password |
| `FNS_NOTARY_TEAM_ID` | Team ID |

CI 流程：`scripts/sign_macos.sh` 对 `build/fns` 执行 `codesign --options runtime --timestamp` 并验证；随后把二进制打成 zip 交由 `scripts/notarize_macos.sh` 调用 `notarytool submit --wait`。公证通过后，`.app/.dmg/.pkg` 会执行 `stapler staple`；zip 不支持直接 staple（解压后的签名仍然有效），脚本会明确跳过。

本机已有证书时可直接使用钥匙串里的 Developer ID，并预先保存公证 profile：

```bash
security find-identity -v -p codesigning          # 确认 Developer ID Application
xcrun notarytool store-credentials fenestra-notary \
  --apple-id "<Apple ID>" --team-id "<Team ID>" --password "<App-Specific Password>"

bash scripts/sign_macos.sh --path build/fns
ditto -c -k --sequesterRsrc --keepParent build/fns build/Fenestra-macos.zip
bash scripts/notarize_macos.sh --artifact build/Fenestra-macos.zip
```

缺少证书时跳过签名，macOS 产物重命名为 `*-unsigned.tgz` / `*-unsigned.zip`；缺少公证凭据时只跳过公证，不影响构建。凭据仅保存在 CI Secrets 与钥匙串，不进入仓库。

### 发布流程（stable / beta）

发布由 `.github/workflows/release.yml` 负责，两种触发方式：

| 触发 | 渠道 | 标签 | GitHub Release |
| ---- | ---- | ---- | ---- |
| 推送 `v*` tag | `stable` | 原 tag（如 `v0.1.0`） | 正式版并标记 latest |
| 推送 `main` | `beta` | `vX.Y.<patch+1>-beta.<run_number>` | 预发布（prerelease） |

三平台产物统一命名为 `Fenestra-<version>-<platform>`（`windows-x64.zip`、`macos.zip`、`linux-x64.tar.gz`），签名凭据缺失时追加 `-unsigned`。自 v2 起**每个 Release 只出一份清单**（旧形态是每平台两份，已随重建作废）：

Windows NSIS 安装包（`windows-x64.exe`，脚本 `packaging/fenestra.nsi`）由开关控制，**默认关闭＝发布行为与旧版一致（仅 zip）**：仓库变量 `FNS_WINDOWS_NSIS=true` 常规开启，或手动 dispatch 运行时的 `windows_nsis` 输入单次试产。开启后清单里 Windows 的安装器条目指向 NSIS `.exe` 并排在归档 zip 之前（zip 仍作为手动下载产物共存），翻默认须晚于真机 `update_check → download → apply → relaunch` 全链验收（fenestra#20）。

GitHub 发布链的执行体有第二条通道（**默认关闭＝仍走旧散装脚本步骤**）：仓库变量 `FNS_RELEASE_SINGLE_SOURCE=true` 常规开启，或手动 dispatch 的 `release_single_source` 输入单次试产，且仅对推送 `v*` tag 的 stable 触发生效（beta 的 tag 序列暂不由该通道表达）。开启后 publish job 用 `fns release` 单一真源跑「清单→验签→上传→打 tag→发布」（state.json 续传：上传前先在交互门停手产出清单，再过 `--yes` 续跑）；Gitee/npm 渠道仍由脚本编排。翻默认独立成笔且晚于 CI 实账（fenestra#10 WP-F）。

- `manifest-feed.json`：Ed25519 签名信封，`files[]` 覆盖全平台全部产物，可直接作为 v2 客户端的 `feed_url`；
- `manifest-feed.payload.json`：签名前的原始 payload，便于审计。

`release_seq` 取工作流运行号（单调递增），`channel` 为 `stable` 或 `beta`。stable 清单只随正式 tag 发布，`main` 的 beta 发布不会覆盖它。stable 客户端使用固定地址（`releases/latest` 只指向正式版）：

```text
https://github.com/LinYuwei82/fenestra/releases/latest/download/manifest-feed.json
```

beta 客户端使用对应 beta tag 下的资产地址。

发布清单签名密钥：

| Secret | 内容 |
| ---- | ---- |
| `FNS_UPDATE_SIGNING_KEY` | Ed25519 私钥（seed 拼接 public_key，128 位十六进制） |

当前项目公钥：

```text
f091ff95fb2f4467ed84446884ee1e1cfdfa7025a7361a593cd9d9a37b8eeaba
```

缺失该 Secret 时仍生成 payload，但跳过签名并输出 warning（客户端无法验签）；轮换密钥需同步更新应用内 `Keyring` 中 `KeyPurpose::Manifest` 用途的公钥（v2 无单钥回退，建议新旧两钥并挂一个发布周期）。

Gitee 镜像：

| Secret / Variable | 内容 |
| ---- | ---- |
| `GITEE_TOKEN` | 可选；Gitee 私人令牌（projects 权限） |
| `GITEE_OWNER` / `GITEE_REPO` | 可选仓库变量，默认 `lin-yuwei168` / `fenestra` |

配置 token 后，正式版与 beta 都会创建 Gitee Release 并上传相同的产物与清单；未配置时输出 warning 跳过，不影响 GitHub 发布。凭据只存在于 Secrets，不进入仓库。Gitee 状态列在 v1 仅预留空列，实装另案。

### 一条龙入口：`fns package` 与 `fns release`

发布链已收进 CLI（配置项＝`Fenestra.toml` 的 `[release]` 段，`fns init` 模板带注释态样例；口径真源 `docs/catchup-release-chain.md`）：

```bash
fns package --dir <project> [--targets zip,dmg,appimage,nsis,msi,deb] [--out DIR]
fns release --dir <project> --dry-run      # 计划表＋只读探测，零写操作
fns release --dir <project> [--yes]        # 执行链
fns release status --dir <project>         # 线上 tag/Release/资产/清单验签实况复查
```

- 阶段链 `plan → build → package → sign(binary) → manifest → sign(manifest) → verify → upload-assets → tag → publish-release → status`，进度落 `.fns-release/<version>/state.json`；中断后重跑同一条命令即从该阶段续跑，已完成阶段自动跳过（v1 无 `--only` 单步模式）。
- 上传前两道硬闸：`verify` 未签清单（零信封）＝停手不上传；默认在写远端前停等确认，非交互终端未显式 `--yes` 一律停（CI 传 `--yes`）。keyless 档（见下条）把第一道闸换成「裸清单三件」＝version 与 tag 一致＋产物地址一律 HTTPS＋payload 非空，且目录里残留别档的信封仍红。
- **零凭据发布（与客户端 `Simple` 档对齐）**：`[release] trust_tier = "simple"` 且**不配** `secret_key_ref` ⇒ `sign(manifest)` 如实出声跳过、只发裸 JSON 清单，前置件里的 `fns-sign` 与 64-hex 公钥都不再是必需；产物证据仍是客户端吃的三件（HTTPS＋SHA-512＋包体操作系统签名）。缺省（不写或写 `high`）＝既有必填口径一字未动；`simple` 但配了引用＝不降级，照旧全签全验；拼错的 tier（含大小写）一律停手，不静默回落。
- 资产判等只信服务端 digest：同名同 digest＝跳过，同名异内容＝停手不覆盖，避免半发布被抹平。
- 私钥引用只接受前缀白名单 `env:VAR`（变量的值＝私钥文件路径）与 `file:PATH`；签名期物化为系统临时目录下 0600 随机名文件，阶段结束即删。引用就近落在项目目录内且未被 `.gitignore` 覆盖时拒跑。
- 分级降级如实回显：macOS 公证缺失＝黄列继续、清单签名缺失＝红列；Windows 无 PFX 凭据＝黄列。不冒充绿。
- 旧脚本仍是编排壳：`fns release` 调用 `scripts/gen_release_manifest.py`、`sign_macos.sh`、`notarize_macos.sh`、`sign_windows.ps1`、`package_appimage.sh`；这些脚本被单独调用时会打 `[deprecated]` 提示（stderr，指向 `fns release` / `fns package`），编排调用自动抑制，脚本本身未删除（删除走清理逐项确认制）。CI `.github/workflows/release.yml` 已加单一真源开关（`FNS_RELEASE_SINGLE_SOURCE` / dispatch `release_single_source`，默认关闭仍走既有步骤，见上文「发布流程」）。

## 资源协议（app://）

```cpp
fns::kernel::RuntimeConfig config;
config.asset_root = "dist";                        // 前端产物目录
config.start_url = "app://localhost/index.html";   // 经自定义协议加载
fns::kernel::Runtime runtime(config, fns::kernel::make_win32_platform());
```

- `asset_path_from_url` 负责 `app://` URL 归一化与百分号解码，拒绝 `..`、反斜杠与盘符；`/xiaotu/` 这类目录式 URL 会映射到 `xiaotu/index.html`；
- `make_directory_asset_provider` / `make_memory_asset_provider` 分别面向磁盘目录与内嵌资源；精确路径未命中时也会尝试 `<path>/index.html`；
- 响应按扩展名推断 `Content-Type`，目录式或无扩展名路径按 `text/html` 处理；
- 资源未命中时交由 `load_asset_or_404` 处理：存在站点根目录的 `404.html` 则回退到该页面（Windows/macOS 返回 404 状态码），否则返回 404 文本；
- 页面内的外部链接（`http(s)` 非回环、`mailto:`、`tel:`）由平台层 `NavigationStarting` / `decide-policy` / `decidePolicyForNavigationAction` 拦截，转交系统浏览器；
- 宿主主动发起的导航（例如原生代码调用 `WebView::load_url`）不转交系统浏览器，这是有意行为：只有页面内用户触发的导航才按外链策略处理；
- 已知限制：`app://` 没有子页基路径语义，资源始终以资源根为基准解析，不支持把应用挂在某个 URL 前缀下再使用根相对路径；
- 需要访问外部接口时显式配置，默认仍只允许同源：

```cpp
config.allowed_connect_origins = {"https://api.example.com"}; // 只追加到 connect-src
```

## 测试

```powershell
ctest --test-dir build -C Release --output-on-failure
```

或直接运行单个测试：

```powershell
build\Release\frame_codec_test.exe
build\Release\cmdgen_test.exe
```

## 生成命令绑定

```powershell
# 生成到 generated/（入库目录）
build\Release\fns.exe gen bindings examples\commands.h generated

# 校验生成物是否与源码一致（CI 使用，漂移时返回非 0）
build\Release\fns.exe gen bindings examples\commands.h generated --check
```

示例输入（`examples/commands.h` 只作为生成器的文本解析样例，不参与应用编译）：

```cpp
struct ReadFileArgs {
    std::string path;
    bool binary = false;
};

FNS_COMMAND
std::string greet(const std::string& name);

FNS_COMMAND_ARGS(thread = "worker", capability = "fs.read", timeout_ms = 5000)
std::expected<std::string, fns::Error> read_file(const ReadFileArgs& args);
```

生成结果：

- `generated/command_registry.gen.cpp`：命令适配器与静态注册表。
- `generated/bindings.gen.ts`：带 TypeScript 返回声明的前端调用封装；带 `--ts-out frontend/src/generated` 时改为写入该目录，前端可直接 `import { greet } from "./generated/bindings.gen"`。

生成器的类型声明与运行时编解码同口径：标量参数直接支持 `std::string / int / bool / double`；`ReadFileArgs` 这类结构体参数需要应用自行特化 `fns::Codec<T>`；返回值支持标量、64 位整型（带引号串，TS `string` 保精度）与本头文件声明的 struct（生成器聚合序列化，无需手写）。生成绑定对非 string 返回值自动 `JSON.parse`，绕过绑定直接用 `window.__fns.invoke` 仍需自行转换。完整边界见 [API 参考](docs/api.md) 的「命令运行时」与[命令序列化设计](docs/cmdgen-serialization.md)。

## 帧协议摘要

| 偏移 | 长度 | 字段 | 说明 |
| ---- | ---- | ---- | ---- |
| 0 | 4 | magic | `"FNS1"`（小端 `0x31534E46`） |
| 4 | 1 | version | 协议主版本，当前 `1` |
| 5 | 1 | type | Invoke / Response / Event / Error / Cancel / Hello |
| 6 | 2 | flags | 压缩 / 二进制 / 单向 / 分片（当前均为保留位） |
| 8 | 4 | id | 请求关联 id，事件为 0 |
| 12 | 4 | method_len | 方法名或主题的 UTF-8 字节数 |
| 16 | 4 | payload_len | 载荷字节数 |
| 20 | 变长 | method | 方法名 / 事件主题 |
| … | 变长 | payload | JSON 或二进制 |

## 前端 IPC 客户端

把 `fns/frontend/ipc_client.h` 中的 `kIpcClientJs` 注入页面后，即可使用：

```js
const reply = await window.__fns.invoke("greet", { name: "Fenestra" }); // 返回 result 文本
window.__fns.onEvent((topic, payload) => { /* 内核事件 */ });
```

帧在 JS 侧构造与解析，C++ 侧由 `KernelIpcBridge` 解码后分发到 `CommandRegistry`；
通道本身是 WebView 的文本消息，二进制帧以 Base64 承载。

## 自动更新（可选模块）

自动更新默认**不编译**，仅在显式开启时作为独立静态库 `fns_updater` 构建，不影响框架默认产物的体积。v2（2026-12-07 重建）参照 electron-updater 的**形态**重写：单份多产物清单、事件流、断点续传、三档安装策略与开机待装。旧实现整体归档为 `fns_updater_back`（见本节末「备用档 v1」）。

**两档信任根，默认是简单的那一档**：

| 档位 | 作者性证据 | 清单形态 | 需要配密钥 | 与安全 |
| ---- | ---- | ---- | ---- | ---- |
| `SecurityLevel::Simple`（**默认**） | HTTPS 传输 ＋ 产物 SHA-512 摘要 ＋ 安装包操作系统签名 | 裸 JSON（无任何信封字段） | 否 | 与 electron-updater 持平 |
| `SecurityLevel::High`（选装） | 上述之外，清单本身再走 Ed25519 签名信封＋`release_seq` 防重放游标 | `{"payload","signature"}` 信封 | 是（`Keyring` 登记公钥） | 提供 electron-updater 没有的**清单防篡改／防重放** |

两档共享同一条顺序（取清单 → 带签名就先验签 → 读身份 → 渠道与降级判定 → 允许后才推进游标），差别只在「作者性证据由谁提供」。**Simple 不是「关掉校验」**：清单一旦带签名就照旧验签，登记了公钥却收到无签名清单会被拒（`InvalidEnvelope`），否则「攻击者把签名剥掉」就成了合法降级。

Simple 档的安全边界要如实读，三处已知收窄：

- HTTPS 判定按**请求地址**：kernel 的 `HttpResponse` 不带最终生效 URL，故 `https → http` 的降级跳转不会复判。请把清单与产物放在不会重定向到明文的地址上。
- macOS 的 `.zip`／Linux 的 `.AppImage` 本身不带可核验的操作系统签名 → 这两档形态下 Simple 实际等于「TLS ＋ 摘要」，与 electron-updater 同一水位（不是更严）。`.app` bundle 与 `.exe`/`.msi` 才走签名核验。
- 签名核验的判定表由 `verify_package_signature()` 给出（`Trusted` / `AdHoc` / `Unsigned` / `Untrusted` / `Unsupported`）：`Unsigned` 拒绝、`AdHoc` 拒绝、系统包管理器等无签名形态记 `Unsupported` 放行。发布链侧的正式签名仍由 `fns-sign` 与 CI 负责，本模块不复算发布链。

```powershell
cmake -S . -B build-updater -G "Visual Studio 17 2022" -A x64 `
  -DFENESTRA_ENABLE_UPDATER=ON
cmake --build build-updater --config Release
ctest --test-dir build-updater -C Release --output-on-failure
```

### 5 分钟接入（Simple 档，默认）

不配密钥、不写信封，清单就是发布产物旁边的一份 JSON：

```cpp
#include "fns/updater/updater.h"
#include "fns/updater/service.h"

fns::updater::UpdaterOptions opt;
opt.feed_url = "https://github.com/your-org/your-app/releases/latest/download/manifest-feed.json";
opt.product = "my-app";
opt.current_version = "1.4.1";            // 默认 Simple＋DeferredAtStartup＋不轮询＋不自动下载
// 私有源（GitHub Release 草稿、带 token 的镜像）才需要这两格，公共源留空即可：
// opt.headers = {{"Authorization", "Bearer <token>"}};
// opt.auth = [](std::string_view url, std::vector<fns::updater::HttpHeaderEntry>& h) { ... };

fns::updater::AutoUpdater updater(std::move(opt));
if (auto info = updater.check_for_updates()) {
    if (info->has_value()) {
        // 已通过信任根的候选版本；platform／arch 由宿主探测后显式传入。
        auto got = updater.download_update(**info, "windows", "x64");
    }
    // nullopt＝没有更新的版本（同版本幂等重取仍返回该条）
} else {
    // info.error() 为 fns::updater::UpdateError
}
```

要「下载—提示—装—重启」的完整姿势，交给 `UpdaterService`（事件流＋轮询＋待装标记），前端订阅即可：

```cpp
fns::updater::ServiceOptions sopt;
sopt.platform = "windows";
sopt.arch = "x64";
sopt.relaunch_exe = R"(C:\Program Files\My App\My App.exe)";

fns::updater::UpdaterService service(std::move(updater), std::move(sopt));
auto sub = service.events().subscribe([](const fns::updater::UpdateEvent& ev) {
    // checking / up-to-date / available / download-progress / downloaded /
    // applying / applied / update-cancelled / error
});
service.start();  // poll_interval == 0 时返回 false（默认不自动轮询，宿主自己点也行）
```

清单 payload 字段：`schema`（必须为 `2`）、`format`（必须为 `"fns-v2"`）、`product`（可选）、`version`、`release_seq`、`channel`（可选）、`releaseNotes`（可空，落到 `UpdateInfo::notes`；**没有 `notes` 别名**）与 `files[]`（必填非空，每项 `url`、`sha512`、可选 `size` / `platform` / `arch`）。**v1 清单（`schema: 1`）在 v2 模块一律返回 `UnsupportedSchema`**，两条谱系互不认领。

> **验证口径**：v2 为重建模块，本节目前的能力按「CI／本机已验证、真机未验证」起账；三平台真机全链（`check → download → apply → relaunch`）逐条补齐后才升档，未升档前不要在生产渠道依赖 `RelaunchNow`。

### 直接吃 electron 的 `latest.yml`（不自建清单）

已经用 electron-builder 发版的应用，不必再产一份 fns 清单：把 `latest.yml` 注成清单来源即可，之后的一切（身份判定、渠道、防重放游标、防降级、下载摘要与包体操作系统签名）与自建清单走同一条路。

```cpp
#include "fns/updater/electron_feed.h"

fns::updater::UpdaterOptions opt;
opt.feed_url = "https://dl.example.com/app/stable/latest.yml";
opt.product = "my-app";               // 与下面的 yml.product 同值，否则按身份不认领
opt.current_version = "1.4.1";        // 三段版本；预发布标记（1.4.2-beta.3）不属于本模型

fns::updater::ElectronFeedOptions yml;
yml.feed_url = opt.feed_url;          // 产物 url 是相对它的裸文件名，由适配器解成绝对地址
yml.platform = "windows";             // electron 每平台一份 yml：平台/架构由宿主盖章，不猜文件名
yml.arch = "x64";
yml.product = "my-app";
// 私有 CDN 才需要：yml.headers = {{"Authorization", "Bearer <token>"}}; 或 yml.auth 回调

auto feed = fns::updater::make_electron_feed_source(client, std::move(yml));
fns::updater::AutoUpdater updater(std::move(opt), client, nullptr, nullptr, std::move(feed));
auto info = updater.check_for_updates();  // 之后与上面的接法完全一致
```

读取的是 `latest.yml` 的**轻量 YAML 子集**（与发布链 `scripts/gen_release_manifest.py` 同一口径）：顶层 `version`／`releaseNotes`＋`files[]` 的 `url`／`sha512`／`size`；未知标量跳过（electron-builder 会加字段），旧版 electron-builder 没有 `files[]` 时吃顶层 `path`＋`sha512`。结构不认的形态一律 `InvalidManifest`，不会尽力猜——`files[]` 之外的缩进块、条目内嵌套、`releaseNotes: |` 块标量、摘要长度不对、`size` 写成 `12KB` 都在这里挡住。

四条边界要如实读：

- **恒要求 HTTPS，不看档位**。electron 清单自己不带签名，明文通道上「改清单」与「改包」无法区分，传输层是这份清单唯一的作者性证据。
- **只在 Simple 且未登记密钥时可用**。登记了 `Keyring` 公钥或切到 `High`，裸 `latest.yml` 一律 `InvalidEnvelope`——它是清单来源的适配器，不是绕过签名档的后门。
- **序号由版本打包**（`(major<<32)|(minor<<16)|patch`）：electron 没有发布序号格，所以「同一版本号重发包体」在这条谱系上无法表达，会被当成已见过的版本；重发请换版本号。
- **语义差**：`stagingPercentage` 忽略（渐进发布在 fns 侧不生效，客户端一律按有更新处置）；blockmap／字节差量不读；`.blockmap` 一类非安装器条目请照旧留在 electron 侧。

### 行为细则（两档共用）

- **单份多产物清单**：一份 `manifest-feed.json` 描述全平台全部产物（`.exe` / `.zip` / `.tar.gz` / `.AppImage` / `.dmg`），客户端按 `platform` + `arch` 选取条目；同平台多产物时**取第一个命中**，清单生成端保证安装器排在归档包之前。`files[]` 保持数组（不扁平成单产物），为归档内多件与未来增量分发留位。
- **签名信封**（High 档形态）：外层为 `{"payload":"<base64>","signature":"<base64>"}`（可选 `key_id`）；先对 payload 原始字节做 Ed25519 验签，再解析，避免篡改字段生效。
- **摘要算法**：产物条目携带 base64 的 **SHA-512**（解码后恰 64 字节），下载边写边算、核对通过才原子落盘；`size` 可缺省（此时跳过体积判据，摘要仍必须匹配）。
- **包体签名核验**（Simple 档的作者性证据之一）：成品改名落盘后、进度终态发出之前过 `verify_package_trust()`；不通过则删掉成品并按 `PackageUntrusted` 返回，不会报「已下载完成」。
- **防降级**：清单版本低于当前版本 → `DowngradeRejected`（两档同规）。
- **版本渠道**：清单可选 `channel` 字段（`stable` / `beta`，缺省 `stable`）。订阅 `stable` 拒绝 beta 发布（`ChannelNotAllowed`）；订阅 `beta` 同时接收两者。
- **防重放**：游标按 **`product` + `format` + `channel`** 三元组分键；`release_seq` 回退 → `ReplayDetected`；同序号但版本不一致同样拒绝；同序号且版本证据一致幂等通过；`release_seq` 为 `0` 一律拒绝（本地未发版哨兵）。游标判定与档位无关，Simple 也不跳过。
- **断点续传**：`.partial` 前缀续传，四种触发（服务端忽略 Range 回整包／206 的 `Content-Range` 回显不符／416 越界／下满后尺寸或摘要对不上）**一律回退全量重下**；取消与网络失败则保留可用前缀，下次继续。
- **轮询与自动下载默认关闭**：`UpdaterOptions::poll_interval = 0` 时 `UpdaterService::start()` 直接返回 `false`；`auto_download = false` 时只报告不取包。

### 使用面

`check_for_updates()` / `download_update()` 的签名在两档下一致，差异只在配置（是否登记公钥、是否显式改 `security_level`）。带公钥登记的 High 写法见下文「进阶：High 档」。

依赖：Ed25519 验签使用仓库内置的公有领域 TweetNaCl 轻量实现，无外部密码学依赖；网络层按平台使用系统 API——Windows WinHTTP、macOS NSURLSession、Linux libcurl（构建期探测，缺失时降级为 `UnsupportedPlatform`），框架不携带 TLS 栈。三平台下载语义一致：默认跟随重定向（上限 20 跳由更新器设定，`updater/src/http_system.cpp:14`）；更新器不传 `timeout_ms`，超时取各平台系统层默认——连接 15s、接收／整体 30s（WinHTTP／libcurl／NSURLSession 同一口径，见 `src/platform/http/`）。

#### 进度与取消

`download_update()` 同步执行，可选注入进度回调与 `std::stop_token`；需要并发时把调用放进宿主自己的线程：

```cpp
auto got = updater.download_update(
    **info, "macos", "arm64",
    [](std::uint64_t received, std::uint64_t total) {
        // total 为 0 表示清单未提供 size；框架不节流，需要限频请自行节流。
    },
    stop_source.get_token());
// DownloadResult{path, bytes, digest}；取消返回 Cancelled 且不留成品
```

已知总大小时，终态进度只在**摘要校验与落盘都成功之后**发出，不会出现「100% 但失败」。摘要与尺寸校验是下载编排的内部步骤，不作为可单独调用的公共 API（否则无法保证「先验签、后解析、再校验、原子落盘」的顺序）。默认重试 2 次，仅针对 `Network` / `HttpStatus`。

#### 事件流

`UpdaterService` 通过 `UpdateEventBus` 广播 9 种事件，前端或 UI 层订阅即可，不必自己轮询回调：

```cpp
fns::updater::ServiceOptions sopt;
sopt.platform = "windows";
sopt.arch = "x64";
sopt.relaunch_exe = R"(C:\Program Files\My App\My App.exe)";

fns::updater::UpdaterService service(std::move(updater), std::move(sopt));
auto sub = service.events().subscribe([](const fns::updater::UpdateEvent& ev) {
    // checking / up-to-date / available / download-progress / downloaded /
    // applying / applied / update-cancelled / error
});
service.start();  // poll_interval == 0 时返回 false（默认不自动轮询）
```

发射在总线锁外进行，`Subscription` 退订幂等，订阅者异常向上抛出而非被吞掉。连续失败按 `retry_backoff_base` → `max_backoff` 指数退避并带抖动；`suppress_repeat_errors` 打开时同一错误只报一次。

`update-cancelled` 是**独立格子，不与 `error` 混发**：宿主主动中止（`std::stop_token` 命中）或 `ApplyStrategy::pre_apply` 否决都走它，载荷带上当前的 `info` 与成品 `package`（启动补装被否决时 `info` 为空、`package` 取待装标记里的路径，且**待装标记保留**）。取消**不计入连续失败数**，退避不会被一次「用户点了取消」推高。

#### 私有源：请求头与鉴权回调

Simple 档跑私有分发（GitHub Release 草稿、需要短期凭据的镜像）时不必自己包 `HttpClient`，配置里两格就够：

```cpp
opt.headers = {{"Authorization", "Bearer <long-lived token>"}};  // 清单与产物请求都附带
opt.auth = [](std::string_view url, std::vector<fns::updater::HttpHeaderEntry>& headers) {
    const auto signed_url = make_presigned_url(url);  // 逐次计算凭据的形态
    if (!signed_url) {
        return false;  // 否决＝AuthFailed，且这次连接根本不发出去
    }
    headers.push_back({"X-Signature", *signed_url});
    return true;
};
```

顺序＝静态头先入表、回调在同一张表上追加（也可以整表重写，例如按 host 收窄凭据）；组装处只钉一条＝**空名头一律丢掉**。回调返回 `false`＝`AuthFailed` 且连接不发出去。清单 GET 与产物下载／续传走同一套组装。另两条与档位绑定的硬门：Simple 档清单地址与产物地址一律要求 HTTPS（否则 `InsecureTransport`，且**不发出请求**），High 档因内容已被签名钉住，不强制 TLS。

清单不从 `opt.feed_url` 取（自家网关、缓存清单、把别家格式翻成 v2）时，宿主注入一个 `FeedSource`，此时上面那两格**不会**替它带凭据——凭据跟着源走。公开的 `make_http_feed_source` 收同样的两参（默认空＝不带头的旧行为）：

```cpp
auto feed = fns::updater::make_http_feed_source(
    http, "https://mirror.example.test/fenestra/feed.json",
    {{"Authorization", "Bearer <long-lived token>"}},  // 静态头先入表
    [](std::string_view url, std::vector<fns::updater::HttpHeaderEntry>& headers) {
        const auto signed_url = make_presigned_url(url);
        if (!signed_url) {
            return false;  // 否决＝AuthFailed，且这次连接根本不发出去
        }
        headers.push_back({"X-Signature", *signed_url});
        return true;
    });
fns::updater::AutoUpdater updater(opt, http, store, nullptr, std::move(feed));
```

给了凭据，源内走的就是与内置路径**同一次** `compose_request_headers`，所以静态先入、同名由回调改写、空名剔除这套顺序完全一致；不给则它调不带请求头的 `get(url)`，与旧行为逐字同。**不随凭据一起来的是档位门**：Simple 的清单 HTTPS 前缀门只判内置路径，注入的源不经它——要这道门就在自己的源里加一次 `url_is_https` 判定，或直接复用 `make_electron_feed_source`（它对 HTTPS 是无条件要求，不看档位）。自己写 `FeedSource` 类同理：凭据与传输层由注入方自负，而取回的文本仍旧**先验签再解析**，信任序不因来源改变（注入既不绕过验签，也不绕过 schema 认领）。

#### 三档安装策略

`UpdaterOptions::install_policy` 决定"下载完之后什么时候装"。electron 的 `nextLaunchInstall` 语义就是默认档，`fns/updater/electron_compat.h` 给了同义别名（`electron::kOnNextLaunch` 与 `electron::installPendingUpdateIfAvailable()`，均为纯别名，不另开实现路）：

| 策略 | electron 侧对应 | 行为 | 平台可承诺范围 |
| ---- | ---- | ---- | ---- |
| `DeferredAtStartup`（**默认**） | `autoUpdater.nextInstall()` / `onNextLaunch` | 退出时只写待装标记，下次启动先装再拉起 | Windows / macOS / Linux 三平台一致可承诺 |
| `ImmediateOnQuit` | — （electron 无此档） | 退出瞬间直接 `apply`；失败只回错误码，**不自动改记待装标记**（要待装由宿主自己调 `write_pending_install`） | Windows / macOS；Linux AppImage 原地替换不承诺 |
| `RelaunchNow` | `autoUpdater.quitAndInstall()` | 装完立刻重启；`relaunch_exe` 为空一律 `ApplyUnsupported` | 目前仅 Windows 有真机账（见上方验证口径）；非 Windows 由宿主自行承诺策略＋relaunch |

启动早期补装的写法（与 electron 心智一致，进程一起来就调一次）：

```cpp
#include "fns/updater/electron_compat.h"

auto strategy = fns::updater::make_nsis_strategy({.installed_path = R"(C:\Program Files\My App\My App.exe)"});
auto pending = fns::updater::electron::installPendingUpdateIfAvailable("updates", *strategy);
// 没有待装＝installed=false 且返回成功；被 pre_apply 否决＝Cancelled 且标记保留，下次再试
```

策略本体仍是可插拔 `ApplyStrategy`：内置 `make_nsis_strategy()`（静默执行 `<package> /S`）、`make_green_tree_strategy(install_root)`（便携目录整树替换）、`make_app_bundle_strategy()`（macOS `.app` 交换）、`make_appimage_strategy()`（Linux 原地替换），也可自行实现接入 Sparkle 等外部安装方式。v2 **不提供单参 `apply_update(package)` 自动派发**——调用即编译失败，必须显式选策略。

### 进阶：High 档（清单防篡改）

把 `opt.security_level` 显式设为 `SecurityLevel::High` 并在 `Keyring` 登记至少一把 `Manifest` 用途公钥，清单就进入「带签名才认、验签先于解析」的轨道：

```cpp
opt.security_level = fns::updater::SecurityLevel::High;
opt.keyring.add({"manifest-2026", fns::updater::KeyPurpose::Manifest,
                 "<64 位十六进制 Ed25519 公钥>"});   // add() 会即时校验密钥形态，返回 expected

// 其余写法（feed_url／product／current_version／check_for_updates）与 Simple 档逐字相同。
```

带公钥登记却收到无签名清单＝`InvalidEnvelope`（不给「剥掉签名就当裸清单」的降级留口）；清单带签名但 base64 坏掉＝`InvalidBase64`，也不算「无签名」。
轮换密钥建议新旧两钥并挂一个发布周期，v2 无单钥回退。

发布链侧的清单签名由 `fns-sign` 生成（见「发布与签名」一节）；Simple 档不需要它。

#### 多密钥 keyring

清单签名密钥与应用内 appcast 密钥按「用途 + key_id」隔离，各自独立验签：

```cpp
fns::updater::Keyring ring;
ring.add({"manifest-2026", fns::updater::KeyPurpose::Manifest, "<64 位十六进制公钥>"});
ring.add({"appcast-2026", fns::updater::KeyPurpose::Appcast, "<64 位十六进制公钥>"});

// 清单信封可带 "key_id"；appcast 签名独立校验：
auto ok = fns::updater::verify_envelope(ring, fns::updater::KeyPurpose::Appcast, envelope);
```

v2 **没有「空 keyring 回退单一 `public_key_hex`」** 这条隐式路径：`Keyring` 在登记时就校验密钥合法性，取清单必须至少有一把 `Manifest` 用途的密钥；多命中 → `KeyAmbiguous`，未命中 → `KeyNotFound`。

#### 清单 profile 与状态存储

`ManifestProfile` 只负责认领与解析，不验签、不比较版本、不做渠道/灰度/强制判定——这些语义始终留在编排层，因此自定义 profile 仍复用同一套 `Keyring` 与多密钥隔离。未注入时使用内置 `make_v2_profile(product)`（`schema == 2` + `format == "fns-v2"`）：

```cpp
class MyProfile final : public fns::updater::ManifestProfile {
   public:
    bool supports(const fns::updater::ManifestIdentity& id) const override {
        return id.schema == 2 && id.format == "fns-v2";
    }
    std::expected<fns::updater::UpdateInfo, fns::updater::UpdateError> parse(
        std::string_view payload_json) const override {
        // 只解析自家字段并填充统一的 UpdateInfo。
    }
};

opt.profile = std::make_shared<MyProfile>();
```

发布状态通过 `ReleaseStateStore::last_seen(const CursorKey&)` / `commit(const CursorKey&, const ReleaseCursor&)` 存取，判重留在编排层。默认实现 `make_file_release_state_store(state_path)` 使用 v2 的多游标文件格式（与 v1 单记录格式不同源）；需要隔离时注入自定义 store，或用 `make_in_memory_release_state_store()` 做离线演练。

### 安装与平台边界（apply 层）

- **Linux AppImage**：原地替换——经 `APPIMAGE` 环境变量定位自身，包复制为同目录 `<name>.new` 后 rename 交换，旧文件保留为 `<name>.old`，可执行位继承。
- **macOS .app**：包为含 `.app` bundle 的 zip（`ditto` 解包，保留元数据与代码签名资源），按当前可执行文件向上定位 bundle 后目录交换，旧目录保留为 `<name>.old`。
- **Windows**：无统一安装布局，由调用方指定策略——`make_nsis_strategy()` 静默执行安装器并以 `VS_VERSION_INFO` 的 FileVersion 做装后回读，`make_green_tree_strategy(root)` 整树替换便携目录。
- **DEB / RPM**：明确走系统包管理器，框架不负责。

待装标记（`DeferredAtStartup` 路径）的硬性顺序＝**读标记 → 复算摘要 → `pre_apply` / `apply` → 成功才清标记**：摘要不符或安装失败时标记保留、下次启动再试，绝不静默吞掉。

`relaunch(exe, argv)` 以新可执行文件 + 完整命令行重启应用（§13.1）：POSIX `execv` 替换当前进程；Windows `CreateProcessW` 拉起新进程后 `ExitProcess(0)` 终止当前进程——成功一律不返回，返回即失败。macOS 传 bundle 内 `Contents/MacOS` 下的可执行文件。relaunch 前必须先 `Runtime::release_single_instance()` 让位（Windows 新进程会撞存活互斥体被误判为 Secondary；POSIX 有 `FD_CLOEXEC` 天然释放，统一口径仍先放）。

```cpp
#include "fns/updater/apply.h"

if (auto got = updater.download_update(**info, "linux", "x86_64")) {
    auto strategy = fns::updater::make_appimage_strategy();
    // ApplyStrategy::pre_apply 在交换前执行可取消的确认/保存，返回 false → Cancelled（§13.2）。
    if (auto installed = fns::updater::apply_update(got->path, *strategy)) {
        runtime.release_single_instance();  // §13.1：先让位，再拉起
        fns::updater::relaunch(*installed, {document_path});  // 成功不返回
    }
}
```

### 备用档 v1（`fns_updater_back`）

v1 原件（单产物清单、`schema: 1`、SHA-256、`check_now / download_now / download_async`、`UpdateConfig::public_key_hex` 单钥回退、手动触发无轮询）整体重命名归档在 `updater-back/`，默认 **OFF**，仅作回退位：构建时改开 `-DFENESTRA_ENABLE_UPDATER_BACK=ON` 即可，两 target 在缓冲期可同时编译。归档代码的行为文档见 `code-wiki/08-updater.md` §7。端到端样例 `examples/update_smoke/` 目前仍接归档档（`CMakeLists.txt:1598`），迁移到新模块随下游改造一并走（重建方案 WP-8）。

## 许可证

本项目采用 [MIT](LICENSE) 许可证。

## 仓库

- GitHub：https://github.com/LinYuwei82/fenestra
- Gitee：https://gitee.com/lin-yuwei168/fenestra
