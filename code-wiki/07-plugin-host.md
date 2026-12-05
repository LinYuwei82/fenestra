# 07 插件与插件宿主

> 两套扩展机制：**进程内动态库插件**（`include/fns/kernel/plugin.h`，稳定 C ABI）与**独立进程插件宿主**（`src/host/` 可执行 `fns_plugin_host` + 父进程管理 `src/kernel/plugin_host*.cpp`，接口 `plugin_host.h`，协议 `plugin_protocol.h`）。设计文档：`docs/plugin-host.md`。

## 1. 进程内插件（C ABI 契约）

`include/fns/kernel/plugin.h`：

- `FNS_PLUGIN_EXPORT` 导出宏（:12-16）。
- `kPluginAbiVersion = 1`（:20）；宿主回调表 `PluginHost` 为**纯 C 结构**，避免跨模块 C++ ABI 依赖（:22-29）。
- 入口签名 `PluginEntry = int(*)(uint32_t abi_version, const PluginHost*)`，**abi 不符必须拒载**（:31-32）。
- `Plugin::open/attach/detach`（:59-65）；析构纪律（:48 注释）：**先摘命令再卸库**，避免悬空调用。
- 辅助域：`plugin_manifest.h`（清单）、`plugin_signature.h`（Ed25519 校验，`signature_policy = "require" | "allow-unsigned"`，config.h:94-105）、`plugin_install.h`（安装/回滚）。

## 2. 宿主协议（`include/fns/kernel/plugin_protocol.h:16-81`）

- `kPluginHostProtocolVersion = 3`（:16）；帧层**复用 FNS1 帧协议**（`fns::ipc::FrameType`，库 `fns_ipc`），但走 **stdio 管道/socketpair 裸二进制**（无 Base64，见 [03 §6.2](03-ipc-protocol.md)）。
- 方法名：`host.hello / host.ready / host.load / host.reload / host.install / host.ping`。
- `PluginHostHello{protocol, abi, pid}`；`PluginHostLoadRequest{command_timeout_ms=30000, serial, signature_policy, public_key, plugin}`，线格式 `v3\0timeout\0serial\0policy\0public_key\0path`（版本前缀兼容解码）。
- `PluginCommandInfo` 行式 `name\tcapability\n`；`PluginHostLoadResult{name, version, abi, commands}`；`PluginHostInstallRequest{load, source}`。

超时/线程模型三层同名：cmdgen 注解默认 30000ms → 表行 `ExecOn` → 宿主 `command_timeout_ms=30000` → 父侧额外 1s 缓冲（`plugin_host_internal.h:242-255`）。

## 3. 宿主进程侧（`src/host/`，目标 `fns_plugin_host`：`CMakeLists.txt:481-489`）

### 3.1 入口与自我约束（`plugin_host_main.cpp:45-186`）

参数：`--fns-plugin-host`（必需）、`--log=`、`--heartbeat-ms=`、`--memory-mb=`、`--cpu-seconds=`；POSIX `setrlimit(RLIMIT_AS/RLIMIT_CPU)` 自我约束（:129-148），Windows `SetErrorMode` + `_set_abort_behavior`（:151-155）；传输为 stdio（:166，管道由父进程建）。

### 3.2 服务器骨架（`plugin_host_server.{h,cpp}`）

- `PluginHostServer(HostTransport&, heartbeat_ms)`（`plugin_host_server.h:14-43`）；handler：hello/invoke/load/reload/install；内置 `CommandExecutor executor_{2}`（双 worker）；`ready_` 门禁。
- 帧循环：`Writer` 互斥串行化写（`.cpp:50-64`）；启动即发 `Hello host.hello`（payload `{protocol,abi,pid}`，:74-77）；心跳 `std::jthread` 周期发 `Event host.ping`（:80-97）；64 KiB 读循环 + `FrameReader` 增量分帧（:99-120）；退出先停 executor 再卸载插件（:126-128）。
- `handle`：`Cancel` 帧 → `executor_.cancel(id)`（:132-148）。
- 握手 `handle_hello`（:150-162）：要求收到 `host.ready` 且协议匹配，否则 `protocol_mismatch`。
- `handle_invoke`（:164-201）：控制方法路由 `host.load/reload/install`；普通命令需 `ready_` 且注册表命中；`interactive` 命令超时置 0（:189）。
- `handle_reload`（:233-268）：先 `prepare_plugin_slot` 新 slot → `wait_idle(kReloadDrainTimeoutMs=5000)` → **先销毁旧 plugin 再销毁旧 registry**。
- `handle_install`（:271-341）：目标等价性校验 → drain → unload → `install_plugin` → 失败 `restore_old` 回滚 → 成功 `finalize_plugin_install`。
- `send_outcome`（:343-362）：`CommandState` → Response/Error 帧，`"cancelled"/"timed_out"` 语义串与主进程口径一致。

### 3.3 Slot——真正 dlopen 的地方（`plugin_host_slot.cpp:24-94`）

**签名校验在 dlopen 之前**（:29-37）；manifest 载入 + `check_plugin_compatibility(kPluginAbiVersion, host version)`（:42-62）；无 manifest 走保守回退（:63-67）；`Plugin::open` 挂到宿主私有 `CommandRegistry`（:69-92）；回传命令清单 `{name, capability}`。

## 4. 父进程侧（`include/fns/kernel/plugin_host.h` + `src/kernel/plugin_host*.cpp`）

### 4.1 公开 API（`plugin_host.h:19-125`）

- `PluginHostOptions{executable, plugin, attach, startup_timeout=5000ms, max_restarts=1, signature, limits(PluginHostLimits), log_path, heartbeat_interval=5000ms}`。
- `PluginHostProcess`：`launch/attach/detach/reload/install_update/alive/healthy/degraded/restart_count/kill/commands/plugin_name/version/abi`。一实例＝一宿主进程＋一插件。
- 生命周期注释（:49-53）：**宿主崩溃时挂起与后续代理调用一律 `Status::Failed`，主进程不受影响**；心跳超 3 个周期视为不健康（:40-41）；资源上限 Windows Job Object / POSIX self rlimit（:17-22）。

### 4.2 连接与调用（`plugin_host_internal.h`）

- `Impl::connect`（:85-171）：spawn → 等 hello → 协议/ABI 校验 → 发 `host.ready` → 发 `host.load`。
- `shutdown`（:178-193）：`close_write` → 等 2000ms → terminate → join reader → `fail_pending`（优雅退出优先）。
- `request`（:208-240）：id 分配、超时清 pending 并**发 Cancel 帧**；`invoke` 等 `command_timeout_ms + 1000`。
- `healthy`（:270-282）：3 个心跳周期内活跃；`read_loop/dispatch/handle_disconnect/fail_pending`（:284-365）。
- 错误宽容解析：`error_from_host_payload`（:40-62）支持 `{"code","detail"}` 信封与旧裸 code，未知文本留 `detail`。

### 4.3 崩溃重建与命令代理

- `Handle::acquire`（:393-415）：发现子进程死亡按需重启；超 `max_restarts` 进入 `degraded`；`note_success`（:417-420）重置连续重启计数。
- 命令面板代理（`plugin_host.cpp:21-99`）：`make_proxy_descriptor` 为宿主每条命令生成 `ExecOn::Worker` 描述符（timeout/serial 取自 attach 选项），handler＝`handle->acquire()` → `impl->invoke(name,payload)` → `note_success()`；`attach` 同名冲突回滚；`detach` 摘除。即：**宿主命令在主进程注册表里表现为普通 worker 命令**，前端无感知。

## 5. 测试与证据

契约测试：`tests/plugin_test.cpp`、`plugin_host_test.cpp`、`plugin_host_reload_test.cpp`、`plugin_host_restart_test.cpp`、`plugin_install_test.cpp`、`plugin_manifest_test.cpp`、`plugin_signature_test.cpp`；fixture 动态库：`plugin_sample.cpp`、`plugin_crash.cpp`、`plugin_crash_once.cpp`（崩溃重建判据）、`plugin_bad_capability.cpp`、`plugin_reload.cpp`。真机证据归档 `docs/evidence/`（如 `fns22-20261205`）。
