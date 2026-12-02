# 插件独立进程宿主设计

同进程 `dlopen` 插件的内存与崩溃域和宿主应用完全共享，一个第三方插件越界写或崩溃会直接带崩整个应用。本设计把插件加载迁移到独立的 `fns_plugin_host` 进程：插件仍以动态库形式加载，但运行在宿主进程内，主进程只保留代理命令。插件崩溃等价于宿主进程退出，主进程观察到 IPC 断开并把等待中的命令转为错误。

## 1. 目标与边界

- **保持 C ABI 不变**：插件依旧导出 `fns_plugin_entry`，通过 `PluginHost::register_command` 注册命令；已有插件二进制无需重编译。
- **崩溃隔离**：插件代码、数据结构、线程都留在宿主进程；主进程不 `dlopen` 任何不可信插件。
- **可观测**：命令结果、错误、超时、取消、宿主退出都能映射为稳定的错误码回到 IPC 前端。
- **渐进落地**：可运行闭环、超时/取消、崩溃重建与降级、打包与默认查找均已实现；后续只需按实际插件扩展协议能力。

非目标（本阶段不做）：插件沙箱（文件/网络权限隔离）、跨语言插件、插件间直接通信。

## 2. ABI 边界

插件侧看到的接口仍是 [`plugin.h`](https://github.com/LinYuwei82/fenestra/blob/main/include/fns/kernel/plugin.h) 中的纯 C 结构：

```c
int fns_plugin_entry(uint32_t abi_version, const PluginHost* host);
```

- 宿主进程内用现有的 `Plugin::open` + `Plugin::attach` 加载并校验 ABI，插件作者无感知。
- 主进程不再持有插件句柄；`Plugin` 保留给可信第一方插件与既有测试使用。
- 新接口 [`plugin_host.h`](https://github.com/LinYuwei82/fenestra/blob/main/include/fns/kernel/plugin_host.h) 负责“拉起宿主 → 加载插件 → 注册代理命令”。
- 插件注册时上报的 `name` 与 `capability` 由宿主原样回传给主进程；主进程用同一 capability 走 `CapabilityPolicy` 检查，权限语义不变。

## 3. 宿主协议与帧格式

复用 [`fns/ipc/frame.h`](https://github.com/LinYuwei82/fenestra/blob/main/include/fns/ipc/frame.h) 的 20 字节帧头（magic `FNS1`、version、type、flags、id、method_len、payload_len），上限 64 MiB。管道是二进制通道，不做 Base64，不再叠加一层 JSON。

| 方向 | FrameType | method | payload |
| --- | --- | --- | --- |
| 宿主 → 主进程 | `Hello` | `host.hello` | `protocol=3\nabi=1\npid=<n>\n` |
| 主进程 → 宿主 | `Hello` | `host.ready` | 同样的键值文本 |
| 主进程 → 宿主 | `Invoke` | `host.load` | `v3\0timeout_ms\0serial\0policy\0public_key\0<utf8 path>` |
| 宿主 → 主进程 | `Response` | 空 | `v3\0name\0version\0abi\0` 后接命令清单：每行 `name\tcapability\n` |
| 主进程 → 宿主 | `Invoke` | `host.reload` | 与 `host.load` 相同的请求编码 |
| 主进程 → 宿主 | `Invoke` | `host.install` | `v3i\0timeout\0serial\0policy\0public_key\0target\0source` |
| 宿主 → 主进程 | `Response` / `Error` | 空 | 重载/安装结果（同加载响应）或带原因的拒绝 |
| 主进程 → 宿主 | `Invoke` | 插件命令名 | 原始命令 payload |
| 宿主 → 主进程 | `Response` / `Error` | 空 | 结果文本 / 稳定错误码 |
| 主进程 → 宿主 | `Cancel` | 空 | 空（id 即被取消请求） |

约定：

- `id` 单调递增，由主进程分配；宿主在 `Response`/`Error` 中原样回填。
- 控制帧与业务帧共用同一编码器，协议版本独立于插件 ABI 版本，两者都在握手时校验。
- 错误码使用 `status_name` 的稳定文本（`not_found`、`forbidden`、`timed_out`、`cancelled`、`failed`）；宿主回传的未识别错误文本不折叠，保留原文进 `detail` 随错误信封下发。
- 宿主在主进程关闭写端后读到 EOF 即退出，不依赖额外 shutdown 报文；后续阶段可加 `host.shutdown` 做优雅退出。
- 协议 v2 的加载报文携带签名策略与公钥（`policy`：`0` = allow-unsigned，`1` = require）。宿主在 `Plugin::open` 之前对插件完整字节做 Ed25519 验签，签名文件固定为 `<plugin>.sig`（可选 `ed25519:` 前缀 + 128 位十六进制签名）。验签失败回 `signature_failed: <原因>`，插件代码不会进入宿主进程。
- 协议 v3 的加载/重载响应追加插件名称、版本与 ABI，主进程可经 `plugin_name()` / `plugin_version()` / `plugin_abi()` 查询。

## 4. 生命周期

1. 主进程按平台创建子进程并接管其 stdin/stdout（见第 6 节）。
2. 宿主发送 `host.hello`，主进程校验协议版本与 ABI 版本后回 `host.ready`。
3. 主进程发送 `host.load`；宿主 `Plugin::open` + `attach`，成功后回传命令清单。
4. 主进程把每个命令注册为 `ExecOn::Worker` 代理；调用时代理把 payload 编码为 `Invoke` 帧。
5. 宿主用固定线程池执行插件处理器，结果按 id 回包；主进程收到后唤醒等待中的代理调用。
6. 任一方断开：宿主读到 EOF 退出；主进程读到 EOF 后把全部等待中的请求标记为失败，`alive()` 变为 `false`。

## 5. 超时、取消与崩溃隔离

- **主进程侧**：代理描述符沿用 `Plugin::AttachOptions::command_timeout_ms`，`CommandExecutor` 到点标记 `TimedOut` 并丢弃晚到结果。
- **代理等待**：代理在 `timeout + 1s` 内等待回包；超时后删除请求记录并发送 `Cancel`，避免宿主无限占用工作线程。
- **宿主侧**：宿主线程池同样按描述符超时；`Cancel` 会取消排队或运行中的任务，晚到结果不再回包。
- **崩溃**：插件崩溃导致宿主进程退出，主进程读端 EOF，所有挂起请求以 `failed` 结束，应用继续运行。下一次代理调用会触发自动重建（重启一次 + 连续崩溃降级为不可用），策略见阶段二。

## 6. 三平台进程创建

| 平台 | 通道 | 创建方式 |
| --- | --- | --- |
| Windows | 两根匿名管道（stdin/stdout） | `CreatePipe` + `CreateProcessW`，`STARTF_USESTDHANDLES` 注入子进程标准句柄，`CREATE_NO_WINDOW` 静默启动 |
| Linux | `AF_UNIX` `socketpair` | `posix_spawn` + `posix_spawn_file_actions_adddup2` 把子端复制到 fd 0/1 |
| macOS | 同 Linux | 同上，`posix_spawn` 在 Apple 平台可用 |

父进程只保留自己一侧的句柄并设置 `FD_CLOEXEC`/清除继承位；关闭写端即可让宿主读到 EOF。宿主的 stderr 在 Windows 指向 `NUL`，避免诊断信息污染协议流。

资源上限：Windows 由父进程创建 Job Object（进程内存上限、用户态 CPU 时间上限、`KILL_ON_JOB_CLOSE`），子进程以挂起状态创建、先加入 Job 再放行；POSIX 由宿主启动时对自身设置 `RLIMIT_AS` / `RLIMIT_CPU`（平台不支持时为尽力而为）。

健康检查：宿主按 `heartbeat_interval` 发送 `host.ping` Event 帧；主进程超过 3 个周期未收到心跳时 `PluginHostProcess::healthy()` 返回 false，而 `alive()` 仍由通道 EOF 决定（心跳只用于诊断，不触发重建）。

日志：`log_path` 非空时宿主安装 JSON Lines 滚动文件出口，记录启动/退出、验签拒绝、加载成功与失败；未配置时宿主只写 stderr（Windows 下 stderr 已指向 `NUL`，因此生产环境应显式配置日志路径）。

## 7. 序列化与 IPC 开销预算

- 每帧固定 20 字节头 + method 字节，payload 原样传输，不做 Base64/JSON 二次封装。
- 代理调用每帧一次写入、一次读取；`FrameReader` 复用接收缓冲并在消费后压缩，稳态无逐帧分配。
- 目标预算：≤ 64 KiB 的帧编解码在 1 µs 量级；本地管道往返额外开销（相对同进程直接调用）目标 < 0.3 ms（P50，本机），主要由两次线程唤醒构成。
- 超过预算时优先调整批量/缓冲策略，而不是改变 ABI。

## 8. 阶段拆解

### 阶段一：可运行闭环（已实现）

- 宿主进程拉起、`hello/ready` 握手、插件加载与命令清单回传。
- 命令转发、结果/错误回传、代理命令注册与摘除。
- 插件崩溃只结束宿主进程，主进程代理调用返回错误、应用不退出。
- 端到端测试覆盖正常调用、非法插件、错误路径与崩溃隔离。

### 阶段二：超时、取消与重建降级（已实现）

- 代理侧等待超时后发送 `Cancel` 帧；宿主取消排队/运行中的任务，晚到结果丢弃（`plugin_host_restart` 覆盖超时路径）。
- 崩溃后下一次代理调用触发热重建：重新拉起宿主、握手、加载同一插件，代理命令无需重新注册；`PluginHostProcess::restart_count()` 记录累计重建次数。
- 连续崩溃超过 `PluginHostOptions::max_restarts`（默认 1）后进入降级：`degraded()` 为真，后续调用固定返回 `Status::Failed`，不再尝试重建；任何一次成功调用会把连续崩溃计数清零。
- 事件回传（插件主动发事件）与多插件宿主仍留待后续。

### 阶段三：工程化（已完成）

- 已完成：宿主加入安装规则，随 `bin` 目录一起打包；`default_plugin_host_path()` 支持按应用可执行文件同目录查找宿主。
- 已完成：`Fenestra.toml` 的 `[plugins]` / `[host]` 声明（宿主路径、重建次数、超时、签名策略与公钥、资源上限、日志路径、探活间隔），全部带行号校验。
- 已完成：插件签名校验（Ed25519，`AllowUnsigned` / `Require` 两种策略，宿主加载前验签）。
- 已完成：资源上限（Windows Job Object / POSIX `setrlimit`）、`host.ping` 心跳健康检查与宿主日志落盘。
- 平台验证与发布产物核对见下节；POSIX 路径只能由 CI 实际执行。

### 阶段四：插件热更新与版本管理（已实现）

- 插件清单 `<plugin>.manifest`：键值行 `name=`、`version=`、`abi=` 必填，`min_host=`、`max_host=` 可选；空行与 `#` 注释忽略；未知键、重复键、非法版本返回带行号的错误。
- 语义化版本按 `major.minor.patch` 解析与比较；`abi` 必须与宿主一致，宿主版本必须落在 `min_host..max_host` 闭区间内，否则宿主拒绝加载或重载。
- `host.reload`：宿主演签 → 加载新插件 → 注册到独立注册表；随后等待运行中的旧命令结束（上限 5 秒，超时回 `busy`），全部成功才整体替换旧插件与注册表；任一步失败保留旧插件并回 `Error`。
- 主进程 `PluginHostProcess::reload()`：成功后按新命令清单全量替换代理命令并更新元信息；注册表冲突时恢复旧代理并回滚宿主，失败不影响旧插件。
- 清单缺失时保持旧行为：`name` 取插件文件名、`version` 为空、`abi` 取宿主 ABI。

### 阶段四续：磁盘级安装更新（已实现）

- 磁盘布局：插件本体与其侧车 `<plugin>.sig`、`<plugin>.manifest` 一并安装；源侧缺少侧车时移除目标对应文件，避免旧签名/旧清单残留。
- `install_plugin()`：先验签、再校验清单，随后把文件复制为同目录 `.new-<nonce>` 暂存，目标先改名为 `.bak-<nonce>`，侧车优先、插件本体最后原子 `rename` 替换；任一步失败自动回滚并清理暂存。
- `host.install`：宿主先排空命令并完全卸载旧插件（释放 Windows 文件映射），再执行磁盘安装与加载；加载失败时把 `.bak` 文件恢复原位并重新加载旧插件。
- 主进程 `PluginHostProcess::install_update()`：成功后用返回的命令清单替换代理命令并更新名称/版本/ABI；失败时旧插件与目标文件均保持原状。
- Windows 下卸载与替换存在短暂映射残留，替换/回滚对共享冲突做有限重试；安装请求的签名策略同时用于新插件与旧插件恢复，轮换公钥时需保证旧版本仍可验签。

## 9. 平台验证与发布产物

| 平台 | 验证方式 | 覆盖内容 |
| --- | --- | --- |
| Windows | 本机真机（Windows 11 + VS 2022） | 全量 `ctest` 51/51；`cmake --install` 与 `cpack -G ZIP` 产物均含 `bin/fns_plugin_host.exe`；Job Object 资源上限、心跳与日志测试实际执行 |
| Linux | CI `unix` job（`ubuntu-24.04` 矩阵项） | 配置/构建/全量 `ctest`（含 `plugin_host`、`plugin_host_restart`、`plugin_signature`）+ `cpack -G TGZ` 产物断言 `*/bin/fns_plugin_host` |
| macOS | CI `unix` job（`macos-latest` 矩阵项） | 同上，`posix_spawn` + `socketpair`、`RLIMIT_AS`/`RLIMIT_CPU` 路径在该矩阵项执行 |
| 质量门禁 | CI `quality` job（`ubuntu-26.04`） | `clang-format --Werror`、500 行上限、`clang-tidy`（含 `src/kernel/plugin_host*`） |

`unix` job 已加入产物断言：TGZ 中必须存在 `bin/fns_plugin_host`；`windows` job 对 ZIP 断言 `bin/fns_plugin_host.exe`。本机无法验证 Linux/macOS 的进程创建、rlimit 与信号语义，结论以对应 CI 矩阵项为准。
