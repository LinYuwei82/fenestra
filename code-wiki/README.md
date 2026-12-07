# Fenestra Code Wiki

**Fenestra** 是一个参照 Tauri 思路、用 C++23 实现的跨平台桌面应用框架：内核与后端逻辑用 C++ 编写，前端可用任意能编译为 HTML/JS/CSS 的技术栈，运行时复用系统 WebView（WebView2 / WKWebView / WebKitGTK）。

本 Wiki 面向**读代码改代码的人**（Code Wiki），按模块分页；面向使用者的文档在 [`docs/`](../docs)（mkdocs 文档站）。所有事实以当前工作树为准，均给出 `file:line` 依据。英文版见 [`en/`](en/)。

## 页面目录

| 页面 | 内容 |
| ---- | ---- |
| [01 架构总览](01-architecture.md) | 分层结构、组合根、端到端数据流、依赖方向 |
| [02 内核层](02-kernel.md) | `Runtime`/`App`、命令执行链、错误模型、内置命令集、线程约束与析构纪律 |
| [03 IPC 帧协议](03-ipc-protocol.md) | "FNS1" 帧布局、编解码 API、错误模型、Base64 承载 |
| [04 平台层](04-platform-layer.md) | `Platform` 抽象、三平台后端对应矩阵、app:// 拦截、HTTP 传输 |
| [05 命令绑定生成器](05-cmdgen.md) | `tools/cmdgen`：词法→AST→校验→发射流水线 |
| [06 fns 工程 CLI](06-cli.md) | `tools/cli`：init/embed/build/dev/gen/icon/package/release |
| [07 插件与插件宿主](07-plugin-host.md) | C ABI 动态库插件、独立进程宿主与崩溃隔离 |
| [08 自动更新器](08-updater.md) | `updater/`（v2）：签名清单 feed、事件流、下载校验、三档安装策略、重启；v1 归档 `updater-back/` |
| [09 前端客户端](09-frontend-client.md) | `window.__fns` 注入脚本、`@fenestra-js/client` npm 包 |
| [10 构建系统与依赖](10-build-system.md) | 根 CMakeLists 选项/目标/依赖探测、CMakePresets、可复现构建 |
| [11 测试与质量闸门](11-testing-quality.md) | tests/、examples/ smoke、bench/、scripts/ 质量脚本 |
| [12 CI 与发布链](12-ci-release.md) | 七个 workflow 文件（含更新器归档/长跑/正文镜像三个夜间或运维件）、签名/公证、发布与清单体系 |

## 仓库顶层布局

```
fenestra/
├─ include/fns/            # 公共头（kernel/ 内核接口、ipc/ 帧协议、frontend/ JS 客户端）
├─ src/kernel/             # 内核实现（组合根、命令、事件、安全、配置、系统集成…）
├─ src/ipc/                # 帧编解码、Base64
├─ src/platform/           # 平台后端：windows/ macos/ linux/ null/ http/
├─ src/host/               # 独立进程插件宿主可执行
├─ tools/cmdgen/           # 命令绑定生成器（fns-gen）
├─ tools/cli/              # fns 工程 CLI（init/embed/build/dev/gen/icon/package/release）
├─ tools/sign/             # fns-sign（Ed25519 清单签名/校验）
├─ tools/e2e_guard/        # 端到端守卫工具
├─ updater/                # 可选 v2 自动更新模块（默认不编译）
├─ updater-back/           # v1 归档（默认不编译，回退位）
├─ packages/fenestra-client/  # npm 前端包 @fenestra-js/client
├─ generated/              # 已入库生成物（command_registry.gen.cpp 等）
├─ tests/                  # 单测 + 平台测试 + fuzz
├─ examples/               # 各能力 smoke 验收样例
├─ bench/                  # 性能基准与历史曲线
├─ scripts/                # 质量闸门、签名公证、打包脚本
├─ packaging/              # NSIS 安装器脚本
├─ docs/                   # 用户文档（mkdocs 站点）
└─ .github/workflows/      # ci / release / docs / fuzz-nightly
```

## 一图速览（依赖方向自上而下）

```
┌──────────────────────────────────────────────────────┐
│ 前端（任意 Web 技术栈）                                │
│   window.__fns (ipc_client.h)  +  bindings.gen.ts     │
└───────────────▲──────────────────────────────────────┘
                │ Base64 帧 / WebView 文本通道
┌───────────────┴──────────────────────────────────────┐
│ 内核 src/kernel                                        │
│   Runtime（组合根）─ CommandRegistry ─ CommandExecutor  │
│   CapabilityPolicy · EventBus · AssetProvider · CSP     │
│   Config(Fenestra.toml) · SingleInstance · Crash/Log    │
└───────────────▲──────────────────────────────────────┘
                │ include/fns/kernel/platform.h 抽象
┌───────────────┴──────────────────────────────────────┐
│ 平台层 src/platform                                    │
│   win32/WebView2 · cocoa/WKWebView · x11/WebKitGTK     │
│   null(无头) · http(WinHTTP/NSURLSession/libcurl)      │
└──────────────────────────────────────────────────────┘

工具链（离线，不参与运行期）：
  tools/cmdgen ──生成──▶ generated/*.gen.* + 前端 TS 绑定
  tools/cli (fns) ──驱动──▶ init / embed / build / dev / package / release
  updater/（v2 可选静态库 fns_updater）  updater-back/（v1 归档 fns_updater_back，默认 OFF）  src/host（独立宿主进程）
```

## 快速运行方式

```bash
# 构建框架 + CLI（CMake ≥ 3.28，C++23 编译器；Linux 需 GTK3/WebKitGTK 开发包，缺则回退 stub）
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel

# 用 fns 起一个示例应用
export FENESTRA_ROOT="$PWD"
./build/fns init hello-fns          # plain / vue / react / …
./build/fns dev --dir hello-fns     # 内置 Vite（127.0.0.1:5173，HMR）

# 测试与基准
ctest --test-dir build --output-on-failure
cmake -S . -B build-bench -DFENESTRA_ENABLE_BENCH=ON && cmake --build build-bench
```

Windows/macOS 完整命令与 zstd、签名、发布细节见 [README.zh-cn.md](../README.zh-cn.md)（中文全册手册）、[10 构建系统](10-build-system.md)、[12 CI 与发布链](12-ci-release.md)。
