# 01 架构总览

> 依据：`include/fns/kernel/runtime.h`、`src/kernel/`、`include/fns/kernel/platform.h`、`src/platform/`、根 `CMakeLists.txt`。分页细节见 [02 内核](02-kernel.md)、[03 IPC](03-ipc-protocol.md)、[04 平台](04-platform-layer.md)。

## 1. 设计范式：内核 + 命令网关 + Web 前端

Fenestra 采用与 Tauri 相同的三层范式，但全栈 C++23、无 Node/Rust 运行时：

1. **前端层**：任意 Web 栈产出的 HTML/JS/CSS。默认由 `fns embed` 以 zstd 压缩内嵌进可执行文件（单文件分发）；`app://` 自定义协议负责供给。
2. **命令网关**：C++ 函数经 `FNS_COMMAND*` 注解声明，`fns gen bindings`（`tools/cmdgen`）离线生成后端注册表 `command_registry.gen.cpp` 与前端 TypeScript 绑定；运行期由 `CommandRegistry` + `CommandExecutor` 分发。
3. **内核层**（`src/kernel`）：组合根 `Runtime` 装配窗口、WebView、IPC 桥、能力策略、事件总线、资源/CSP、配置、崩溃恢复与系统集成。
4. **平台层**（`src/platform`）：`Platform` 纯虚接口之后是三套真实后端与无头/stub 回退，内核不触碰任何 OS API。

三条贯穿全局的架构纪律：

- **`std::expected` 优先于异常**：热路径不依赖异常控制流；统一错误码 `fns::kernel::Status`（`include/fns/kernel/status.h:12-21`），`Result<T> = std::expected<T, Status>`（:47-48）。
- **单文件 ≤ 500 行**（第一方新改文件）：因此有大量同域拆分文件（`runtime_*.cpp`、`fs_commands*.cpp`、`single_instance_*.cpp`、`x11_webview_*` 等），由 `scripts/check_line_limit.py` 执法。
- **确定性生成物入库**：`generated/*.gen.*` 排序稳定、无时间戳，`--check` 检测漂移（CI quality 任务）。

## 2. 分层与依赖方向

```
应用 main()（fns init 模板 / examples）
   │ 构造 RuntimeConfig + 选择平台工厂（编译期三分支）
   ▼
fns::kernel::App ──薄转发──▶ fns::kernel::Runtime（组合根）
   │                              │ 持有
   │                              ├─ Platform（unique_ptr，注入）
   │                              ├─ CommandRegistry / EventBus / CapabilityPolicy（值成员）
   │                              ├─ CommandExecutor（worker 线程池）
   │                              ├─ AssetProvider 包装链（about → csp → 目录/内存/内嵌）
   │                              ├─ vector<WindowSlot>{Window, WebView, KernelIpcBridge, DevMetricsPanel}
   │                              └─ SingleInstance / Crash / Log / Metrics / Diagnostic / Tray / …
   ▼
KernelIpcBridge ◀──Base64 帧──▶ WebView 文本通道 ◀──▶ window.__fns（页面 JS）
```

依赖是严格单向的：

| 层 | 允许依赖 | 禁止 |
| ---- | ---- | ---- |
| `src/kernel` | `include/fns/**`（含 `platform.h` 抽象） | 直接 include 任何 win32/cocoa/x11 头 |
| `src/platform/*` | 内核公共头 + 各自 OS SDK | 反向依赖 kernel 实现 |
| `tools/*`、`updater/`、`updater-back/`、`src/host` | `include/fns/ipc`（复用帧协议）、系统 API | 不参与框架运行期链接（updater/updater-back/host 为可选独立目标） |

平台后端**没有运行期探测**：应用代码在编译期用 `_WIN32/__APPLE__/else` 选择 `make_win32_platform()` / `make_cocoa_platform()` / `make_x11_platform()`（`tools/cli/src/templates_project.cpp:55-59`）；CMake 侧按平台只编对应 `fns_platform_*` 目标并 alias 到 `fns_platform`（`CMakeLists.txt:758-957`，详见 [10 构建系统](10-build-system.md)）。

## 3. 端到端数据流（一次 invoke 的旅程）

```
① 页面:  greet("Fenestra")                       [bindings.gen.ts]
② 页面:  window.__fns.invoke → 构 20B 小端帧 → Base64 → postMessage
         [include/fns/frontend/ipc_client.h:81-96, 207-215]
③ WebView 文本通道（win32 WebMessageReceived / cocoa 脚本 handler /
   x11 script-message-received，消息名统一 "fns"）
④ 宿主:  KernelIpcBridge::handle → base64_decode → ipc::decode
         [src/kernel/ipc_bridge.cpp:124-147]
⑤ 宿主:  查找 CommandRegistry → CapabilityPolicy 检查（默认拒绝）
         [ipc_bridge.cpp:149-178; security.cpp:23-32]
⑥ 宿主:  分支：Main/sync_ok 当前线程直跑；否则 CommandExecutor 投递
   线程池（Pending→Running→Responded/Failed/Cancelled/TimedOut，超时/取消
   晚到结果丢弃；serial 同名串行；interactive 豁免超时）
         [command_executor.cpp:61-411]
⑦ 宿主:  sink 回调切回 UI 线程 → Response/Error 帧 → encode → Base64
         → WebView::post_text [ipc_bridge.cpp:215-291]
⑧ 页面:  pending[id] 结算；错误按 code 映射 AbortError/TimeoutError/Error
         [ipc_client.h:148-204]
```

事件方向相反：内核 `EventBus.publish` + `IpcBridge::send_event` → Event 帧 → 页面 `onEvent`（诊断事件 `navigation.intercepted` / `csp.violated` / `asset.miss` 同通道）。

## 4. 组合根与生命周期

`Runtime(RuntimeConfig, unique_ptr<Platform>)` 是唯一装配点（`runtime.h:47`）。关键序列（`runtime.cpp:117-260`，逐步细节见 [02 内核层 §2](02-kernel.md)）：

```
initialize(): 崩溃上下文/恢复 → 单实例判定 → AssetProvider 装配 →
  CSP 选择 → about/csp 资源包装链 → 注册内置命令（先于建窗）→
  退出拦截/会话结束接线 → WebView 用户数据目录 → 窗口状态快照 →
  首窗 add_window → 无障碍轮询 → 单实例监听 → 冷启动外部事件 → DevReloader

run():    逐窗 show() → Platform::run()（进平台主循环）
         返回后 persist_window_state_snapshot()
```

**析构顺序即正确性**：`Runtime` 成员声明顺序被刻意编排（`runtime.h:412-471` 逐成员注释）——single_instance 监听最早停、executor 必须先于窗口槽停止、assets 必须活得比 WebView 久、tray/watcher 靠"最后声明先析构"。异步回调用两个 `shared_ptr<atomic<bool>>` 令牌（`window_teardown_alive_`、`hotkey_alive_`）兜住"排到 UI 线程的块晚于析构到达"。

## 5. 模块地图（谁负责什么）

| 模块 | 位置 | 一句话职责 | 详见 |
| ---- | ---- | ---- | ---- |
| 内核运行时 | `src/kernel/` | 组合根、命令执行、事件、安全、资源、配置、系统集成、崩溃/日志/指标 | [02](02-kernel.md) |
| IPC 协议 | `include/fns/ipc/`、`src/ipc/` | "FNS1" 帧编解码 + Base64 承载 | [03](03-ipc-protocol.md) |
| 平台后端 | `src/platform/{windows,macos,linux}` | 窗口/WebView/app://拦截/系统集成三套实现 + null/stub 回退 | [04](04-platform-layer.md) |
| HTTP 传输 | `src/platform/http/` + `include/fns/kernel/http_transport.h` | WinHTTP / NSURLSession / libcurl / none 四选一 | [04 §6](04-platform-layer.md) |
| 绑定生成器 | `tools/cmdgen/` | 解析注解 C++ 头 → 注册表 C++ + TS 绑定（自带词法/AST，不依赖 libclang） | [05](05-cmdgen.md) |
| 工程 CLI | `tools/cli/`（`fns`） | init/embed/gen bindings/icon/build/dev/package/release | [06](06-cli.md) |
| 动态库插件 | `include/fns/kernel/plugin*.h` | 稳定 C ABI 的进程内插件 | [07](07-plugin-host.md) |
| 插件宿主 | `src/host/`（`fns_plugin_host`） | 独立进程隔离、代理命令、崩溃重建降级 | [07](07-plugin-host.md) |
| 自动更新 | `updater/`（v2）＋`updater-back/`（v1 归档，默认 OFF） | 单份签名 feed + 防降级/防重放 + 多产物下载校验 + 三档安装策略 + 事件流 + relaunch | [08](08-updater.md) |
| 前端包 | `packages/fenestra-client/` | npm `@fenestra-js/client`（纯 JS+类型，无原生绑定） | [09](09-frontend-client.md) |
| 生成物 | `generated/` | `command_registry.gen.cpp` 等，入库 + `--check` 防漂移 | [05](05-cmdgen.md) |
| 质量闸门 | `scripts/`、`.github/` | 格式化/静态检查/行数/供应链/基准回归/签名发布 | [11](11-testing-quality.md)、[12](12-ci-release.md) |

## 6. 关键架构决策（从代码注释与文档提炼）

1. **复用系统 WebView 而非捆绑浏览器**：体积与内存换实现复杂度；三引擎差异被 `WebView` 抽象与 `src/platform/webview_csp.h` 等共享辅助抹平，能力缺失按注释"如实降级，不伪造"（如 WebKitGTK ≥ 2.44 无 CSP 违规钩子时留空）。
2. **二进制帧 + 文本通道**：帧协议紧凑（20B 头）且可被 JS/C++ 双侧零依赖实现；通道复用 WebView 消息，避开自建 socket 的权限与 CSP 问题。
3. **安全默认拒绝**：`CapabilityPolicy` 默认 `default_allowed_=false`（`security.cpp`）；`app://` 路径归一化拒绝 `..`/反斜杠/盘符（`asset.cpp:87-116`）；shell 命令永不拼命令行字符串（数组传参，`shell_commands.h:17-20`）；`fns dev` 只允许回环地址。
4. **协作式取消而非强杀**：`std::stop_token` 贯穿 `CommandContext`，超时/取消只保证"晚到结果被丢弃"，不强中断处理器。
5. **平台能力显式降级**：接口默认实现即"不支持"，前端凭错误码 `not_supported` 与 `accessibility_support()` 等查询接口决定回退路径；能拦的（Windows Query 阶段）与不能拦的（其余会话结束通知）在 `platform.h:110-117` 与 `README.zh-cn.md` 中如实声明。
6. **离线生成器自研词法/AST**：不依赖 libclang，保证 CI 三平台可复现（`tools/cmdgen/`）。

## 7. 运行方式速查

| 场景 | 命令 |
| ---- | ---- |
| 构建框架 | `cmake -S . -B build && cmake --build build --parallel`（Windows 用 VS 2022 生成器） |
| 新建应用 | `./build/fns init hello [--template vue|react|…]` |
| 开发（HMR） | `./build/fns dev --dir hello`（内置 Vite 锁 127.0.0.1:5173；`--no-vite` 走指纹轮询） |
| 生成绑定 | `./build/fns gen bindings src/commands.h generated [--ts-out frontend/src/generated] [--check]` |
| 嵌入资源 | `./build/fns embed frontend generated/assets.gen.cpp`（默认 zstd；`--compress=none` 仅调试） |
| 构建应用 | `FENESTRA_ROOT=$PWD ./build/fns build --dir hello` |
| 打包/发布 | `./build/fns package --dir <app> [--targets …]`；`./build/fns release --dir <app> --dry-run|--yes`（阶段机 + state.json 续传） |
| 测试 | `ctest --test-dir build -C Release --output-on-failure` |
| 基准 | `cmake --preset` + `fns_bench`（历史比值回归判据 `scripts/bench_history.py`） |
| 质量闸门 | `bash scripts/format.sh --check`、`python scripts/check_line_limit.py`、`python scripts/gen_sbom.py` |

各场景的完整口径见对应分页与 `docs/getting-started.md`、`CONTRIBUTING.md`。
