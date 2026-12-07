# 02 内核层（include/fns/kernel + src/kernel）

> 内核是框架的主体：组合根、命令执行、事件、安全、资源、配置、崩溃恢复与系统集成全部在此。平台差异只通过 `platform.h` 抽象进入。

## 1. 组合根 `Runtime`（`include/fns/kernel/runtime.h`）

定位注释（runtime.h:43-44）："组合根：持有平台、窗口、WebView 与各子系统，只负责装配与生命周期。支持多窗口：每个窗口拥有独立的 WebView 与 IPC 桥，共享命令/事件/安全策略"。

- 构造 `Runtime(RuntimeConfig, unique_ptr<Platform>)`（:47），拷贝禁用；`App` 门面（`app.h:10`）仅做逐方法一行薄转发，唯一成员是 `Runtime runtime_`（`app.h:47`、`src/kernel/app.cpp:8-49`）。
- 生命周期：`initialize()`（:54）→ `create_window()`（:58）→ `run()` / `quit()`（:61-62）。
- 访问器：`commands()/events()/security()/assets()/platform()/about()/fs_temporary_scope()`（:65-78）。
- 窗口管理：`window()/webview()/ipc()/window_count()/window_at()/webview_at()`（:89-96）、`focus_window/set_window_parent/set_window_modal/close_window`（:103-109）、`set_window_dirty`（:114）。
- 事件投递 `deliver_topic_to_window(index, topic, payload)`（:119-120，**须平台 UI 线程**，Worker 命令经 `platform().post` 转投）。
- 单实例：`claim_instance()/instance_state()/release_single_instance()`（:130/:133/:139，release 为 updater relaunch 让位，Windows CreateProcessW 竞态必须先放；契约注释原文 :135-138）。
- 外部事件：`enable_deep_link_events()/enable_file_open_events()/take_pending_documents()/take_pending_external_events()`（:138-154）。
- 系统集成：`tray()/notify()/剪贴板六种/eval_script/export_pdf/set_file_drop_handler/perform_standard_edit`（:157-182）、`show_file_dialog`（:189，**必须 UI 线程**，误用回 `WrongThread`）、`set_secret/secret/delete_secret`（:221-223）、`set_menu_bar`（:227）、无障碍五方法（:232-241）、热键（:245-256）、自启（:260-270，**一律回读真状态、绝不内存缓存**）。
- 韧性：`last_crash()`（:211）、`restart_webview(index)/webview_restart_count`（:215-218）。

### 1.1 WindowSlot 与析构纪律

私有 `WindowSlot`（runtime.h:274-293）= `{window, webview, ipc, metrics_panel}` 四个 unique_ptr + `last_url/last_html/title/accessibility/restarts/dirty/closed`。两条硬规则：

- **拆除顺序**：指标面板 → IPC 桥 → WebView → 窗口（:273 注释；实现 `detach_window_slot`，`runtime_window.cpp:303-316`）。
- **closed 墓碑**：槽位向量禁 erase，关闭只置 `closed` 标记以保持窗口索引稳定（:289-292）。

`Runtime` 成员声明顺序本身就是析构契约（runtime.h:412-471，逐成员注释）：

| 成员 | 约束 |
| ---- | ---- |
| `ui_thread_id_`（:415） | 创建 Runtime 的线程＝窗口/对话框合法线程 |
| `executor_`（:417） | **必须先于窗口槽停止**，避免回调落到已销毁 IPC 桥 |
| `about_`（:420） | 先于 `assets_` 构造、晚于其析构（资源包装器持有引用） |
| `assets_`（:422） | 先于 `windows_` 声明（析构时 WebView 仍可安全读资源） |
| `window_teardown_alive_` / `hotkey_alive_` | `shared_ptr<atomic<bool>>` 令牌：主线程排队拆除块不得在 Runtime 析构后触碰 this |
| `tray_`（:447）、`single_instance_`（:450）、accessibility watcher（:471） | 靠"最后声明先析构"，先停线程/回调再销毁平台 |

`initialize()` 的 20 个步骤、`add_window/attach_webview` 内部顺序及理由，见本报告文末 §2 展开（也见 `runtime.cpp:117-369` 行内注释）。

## 2. 配置体系

### 2.1 `RuntimeConfig`（`runtime_config.h`，从 runtime.h 拆出守 500 行门槛）

- `AccessibilityOptions`（:23-29）：name/webview_name/role/tab_cycle。
- `QuitGuardOptions`（:39-59）：框架级退出拦截（找脏窗→激活→确认→force 重入）；与 `intercept_app_quit` 互斥且优先（:33-38）；无 `save` 回调时三选一降级为二选一。
- `RuntimeConfig` 关键字段（:61-163）：`window/start_url/start_html/asset_root/asset_provider`；`dev_reload`（env `FNS_DEV_ASSETS`/`FNS_DEV_RELOAD`）；CSP 域（`allowed_connect_origins`、`strict_csp`←env `FNS_STRICT_CSP`）；`webview_auto_restart=true`/`webview_max_restarts=3`；`ipc_workers=0`（0＝硬件并发度钳 2..8）；单实例/深链接/`openable_extensions`/`activate_on_forward`；`exit_on_last_window_closed=true`；崩溃域；`app_id`/`webview_user_data_dir`；窗口状态持久化；`ShellConfig shell`/`HttpConfig http`（**"未声明＝命令面不存在"**）。

### 2.2 `Fenestra.toml` 声明式配置（`config.h` + `config_binding.h`）

- `parse_app_config`（config.h:175）解析 TOML 子集（含表数组头 `[[shell.allowed]]`，`config.cpp:66-80`）。
- 错误带行号：`ConfigError{kind,line,message}`，`ConfigErrorKind{Syntax,InvalidValue,UnknownSection,UnknownKey,MissingRequired}`（:14-29）；不可读文件回行号 0 的 Syntax 错（`config_binding.h:12`）。
- 节结构：`PermissionConfig/PackageConfig/UpdateConfig/ShellConfig/HttpConfig/PluginConfig/HostConfig/InstanceConfig/CrashConfig/WebViewConfig/RuntimeTuning` → 总视图 `AppConfig`（:32-171）。
- 绑定：`load_app_config`（config_binding.h:12）+ `apply_runtime_options`（:18，只应用窗口/安全/实例/崩溃/运行时及标识、WebView 目录）+ `apply_permission_options`（:23，应用后续 `security()` 调用仍可覆盖）。实现 `config_binding.cpp:25-64`，含 `start_url = "app://localhost/" + entry`。

## 3. 窗口与 WebView 抽象

### 3.1 `Window`（`window.h:36-143`）

- `WindowOptions`（:16-27）：title / 1280×800 客户区像素 / resizable / frameless / transparent。
- 基本：`show/hide/close/is_open/set_title/client_size/get_state`（:40-58，状态为物理像素、主屏原点锚定）。
- 非虚统一入口 `apply_state()`（:64，实现 `src/kernel/window_state.cpp`：先 `clamp_window_state` 再交 protected `apply_state_raw`）。
- 三个回调挂钩（注释含狗粮判例）：`set_close_request_handler`（:69-76，悬置原生关闭、UI 线程恰触发一次、不调 close() 即取消）、`set_focus_handler`（:80）、`set_closed_handler`（:84，真实关闭恰一次）。
- 父子/模态（:87-96）、无障碍名称/角色默认 NotSupported（:100-109）、无边框 `set_drag_regions/start_drag/maximize/unmaximize`（:115-126，drag_regions 替换语义）。

### 3.2 `WebView`（`webview.h`）

- 回调类型族（:18-44）：`NavigationCallback / MessageCallback（Base64 帧文本）/ CrashCallback / EvalResult / PdfExportResult / FileDropCallback`。
- 纯虚：`load_url/load_html/eval/resize/on_navigation_completed/on_message/post_text/set_asset_provider`（:52-121；**provider 生命周期需长于 WebView**）。
- 可选默认实现：`eval_with_result`（:60）、`export_pdf`（:68，受理后回调恰一次）、`set_file_drop_handler`（:76）、`perform_standard_edit`（:82）、`print`（:88，默认注入 `window.print()`）、`on_crashed`（:109）、`on_diagnostic`（:114，**回调可能来自平台回调线程，实现方自行切线程**）、无障碍三方法（:124-137）。

## 4. 命令体系（三层）

### 4.1 注册表 `CommandRegistry`（`command.h`）

- `enum class ExecOn { Main, Worker }`（:24）；`CommandHandler = function<CommandResult(string_view payload)>`（:86，**线格式文本进、文本出**）。
- `CommandDescriptor`（:93-110）：`name / capability / exec_on(默认 Worker) / timeout_ms=30000 / one_way / serial(同名串行) / interactive(豁免超时仍受 Cancel) / sync_ok(允许留在 IPC/UI 线程同步执行)`。
- `CommandError{Status code; std::string detail}`（:27-33）→ `CommandResult = expected<string, CommandError>`（:36）；**错误信封唯一构造点** `make_error_envelope(code, detail)`（:91，实现 `command.cpp:80-87`，detail 在此 json_escape）。
- 命令上下文：`CommandContext{Runtime*, optional<size_t> window_index, std::stop_token cancel}`（:47-53，**协作式取消**）；线程本地来源 `current_command_window_index()`（:40）；RAII 安装器 `CommandContextScope`/`CommandWindowScope`（:61-83）。
- `CommandRegistry`（:113-154）：`add`（重名拒绝）、`find`（稳定指针——底层 `std::map` 节点地址稳定，:147-148 注释）、`invoke(name,payload,source_window,cancel)`、`set_runtime(Runtime*, Platform*)`（:135，platform 指针兼作 Main 命令 UI 线程 marshaling 判据）、`mutable std::shared_mutex`（:153）。
- Main marshaling（`command.cpp:121-164`）：跨线程调 Main 命令＝`promise/future + platform->post`，UI 线程内先 `CommandWindowScope` 钉定来源窗口防串染；同 UI 线程直调避免自死锁。锁内复制 handler 允许处理器内部再访问注册表。

### 4.2 cmdgen 生成物运行时（`include/fns/command_runtime.h`，命名空间 `fns`）

- `Value`（:22-68）：内部存合法 JSON 文本 + error 标志 + json_text 标志；**64 位整型出带引号字符串**防 JS 2^53 精度丢失（:42-48）。
- `Value::View`（:71-104）：零拷贝参数视图；`require<T>(key)` 仅支持 string/int/bool/double（static_assert），缺失/类型不符抛 `runtime_error`，由 `CommandRegistry::invoke` 统一转 Failed（注释 :76-77）。
- `CommandEntry`（:107-117）：静态命令表条目，**字段顺序与 cmdgen 生成物初始化列表严格一致**。
- `Codec<T>::from(Value::View)`（:121-124）：结构体参数解码入口（返回值侧由生成器聚合序列化）。
- 实现 `command_runtime.cpp`：严格整段 JSON 校验（:41-63）、手写 `require_int` 扫描（:151-181）、`require_double` 因 Apple libc++ 浮点 `from_chars` 缺失改用 strtod（:223-230）；依赖私有 `src/kernel/json_text.h`。

### 4.3 执行器 `CommandExecutor`（`command_executor.h/.cpp`）

- 状态机 `CommandState{Pending,Running,Responded,Failed,Cancelled,TimedOut}`（h:19-26）：Cancelled/TimedOut 可在 Pending 或 Running 阶段发生，**晚到结果一律丢弃**。
- `submit(id,name,job,timeout_ms,serial,sink)` / `cancel(id)` / `state(id)` / `pending_count()`（回归判据：终态后应回 0，:63-65）/ `stop()` / `wait_idle(timeout)`（热重载前确认无任务跑旧插件代码，:70-72）。
- `CommandOutcomeSink` 注释（:35-38）：**可能在超时线程或工作线程触发，调用方负责切回 UI 线程**。
- 实现（`command_executor.cpp:61-411`）：N 个 `worker_loop` + 1 个 `timer_loop`；默认 worker 数 `clamp(hardware_concurrency,2,8)`（:53-57）；serial 同名占用进 `serial_lanes_`（:149-158），排队中的串行任务同样受超时约束（:166-168）；`--running_` 独立计数配合 `wait_idle`（:261-266：超时/取消后处理器可能仍在跑，热重载必须等它）；超时批量处理时锁外逐个 `request_stop()`（:317-327，**超时也触发协作取消**）；`cancel` 先持 shared_ptr 副本再 erase（:181-183）。执行器零平台依赖，可独立单测。

## 5. IPC 桥 `KernelIpcBridge`（`src/kernel/ipc_bridge.cpp`）

工厂 `make_kernel_ipc_bridge(commands, security, events, webview, executor*, post_to_ui, window_index, runtime*)`（`ipc.h:60-63`）。流程编号：

1. `handle(raw)`（:124-147）：解码失败→`reject()`（`ipc.bad_request` 指标 + Error 帧 `{"code":"bad_request"}`）；`Cancel` 帧→`executor_->cancel(id)`；非 Invoke 一律 reject。
2. `handle_invoke`（:149-178）：未注册→NotFound；capability 非空且被拒→Forbidden + `Diagnostic::forbidden` 作 detail；`record_recent_command`（:164，崩溃报告据此还原）；Worker 且非 sync_ok→`submit_worker`，否则当前线程直跑。
3. `submit_worker`（:181-232）：job 内在 Worker 线程用 `CommandContextScope` 恢复完整来源上下文；handler 异常统一转 Failed；sink 带 `alive_` 双检 + `post_to_ui` 切回 UI。
4. `send_outcome`（:234-257）：Responded→Response 帧；Failed→Error 帧；Cancelled→`"cancelled"`；TimedOut→`"timed_out"`+`ipc.timeout` 指标。
5. `send_frame`（:276-290）：帧缓冲必须栈/局部（工作线程与主线程并发调用）→ Base64 → `post_text`。
6. 析构（:54-57）：`alive_->store(false)`，晚到回调自行退出。

`IpcBridge` 接口约定（`ipc.h:35-52`）：`emit_event`＝publish EventBus + 回传页面；`send_event`＝仅回传帧（EventBus 由调用方 publish 一次），实现须把投递切回 UI 线程并带存活标记；`emit_diagnostic` 只做 publish + 帧回传（JSONL 由 `Diagnostic::report` 负责）。

## 6. 错误模型总表

| 层 | 类型 | 位置 |
| ---- | ---- | ---- |
| 内核统一状态码 | `Status{Ok,NotSupported,InvalidArgument,NotFound,Forbidden,WrongThread,Failed,Conflict}`（**只追加不重排**，:9-11 注释） | `status.h:12-21` |
| 稳定文本名 | `status_name()` → `"ok"/…/"conflict"`，日志与 IPC Error 帧共用 | `status.h:24-44` |
| 统一结果 | `Result<T> = std::expected<T, Status>` | `status.h:47-48` |
| 命令层 | `CommandError{Status,detail}` / `make_error_envelope` | `command.h:27-36, 91` |
| 线格式扩展 code | 上表文本 + `"cancelled"/"timed_out"/"bad_request"` | `ipc_bridge.cpp:246-251` |
| cmdgen 运行时 | `fns::Error{message}`；`Value::error` 出 `{"error":…}` | `command_runtime.h:13-15` |
| 帧层 | `ipc::Errc` 七值 | `include/fns/ipc/error.h:8-16` |
| 配置 | `ConfigError{kind,line,message}` | `config.h:14-29` |
| 诊断文案纪律 | 三要素（发生了什么+具体值+改哪个字段），统一 `Diagnostic::forbidden/navigation_intercepted/csp_violation/asset_miss` | `diagnostic.h:9-55` |
| 异常策略 | handler 抛异常→Failed+摘要（command.cpp:62-76 / ipc_bridge.cpp:203-211 / command_executor.cpp:251-260 三处同口径） | — |

## 7. 事件与安全

- **`EventBus`**（`event.h`）：`subscribe` 返回非零 `SubscriptionId`（0 保留无效）、`unsubscribe/publish/subscriber_count`。实现（`event.cpp:31-50`）：**锁内复制处理器列表、锁外调用**（允许回调内退订）；单个订阅者异常被吞。
- **`CapabilityPolicy`**（`security.h:12-31`）：`allow/deny/is_allowed/set_default`；**默认拒绝**（`default_allowed_=false`）；实现（`security.cpp:10-32`）allow/deny 互斥，判定顺序 deny > allow > default。能力名与命令/域同名（如 `fs.read`），拒绝时 Error 帧带 `{"code":"forbidden","detail":…}` 修复指引。

## 8. 资源与 CSP

- `AssetProvider::load(path)→optional<string>`（`asset.h:21`）；`asset_path_from_url`（:27）解析 `app://` 并拒绝 `..`/反斜杠/盘符；`make_directory_asset_provider` / `make_memory_asset_provider`（:33-37）；`load_asset_or_404`（:42-44，站点 `404.html` 兜底 + `asset.miss` 事件）。
- 实现（`asset.cpp`）：单资源上限 `kMaxAssetBytes=64MiB`（:15）；`normalize_logical`（:87-116）；逻辑路径按 UTF-8 解释避免 Windows ANSI 码页损坏（:118-122）；目录式 URL 回退 `index.html`（:135-141）。
- CSP（`csp.h`）：`kDefaultCsp`（:13-16）、`kDevLoopbackCsp`（:20-26，仅对回环放宽）、`select_content_security_policy`（:36）、`inject_csp_meta`（:49）、装饰器 `make_csp_asset_provider`（:52-53）。
- 资源包装链（`runtime.cpp:163-164`）：原始 provider → `make_about_asset_provider`（`__fenestra/about.*` 框架路由优先，`about.h:152-153`）→ `make_csp_asset_provider`。
- `AboutService`（`about.h:118-140`）：`set_*` 限 initialize 之前；`info()/page_html()` 任意线程；`AboutAction.command|handler` 二选一。

## 9. 内置命令集

| 域 | 命令 | 关键文件 | 纪律 |
| ---- | ---- | ---- | ---- |
| window | `window.self_info/close/app.quit/window.set_dirty` | `runtime_window.cpp:56-114` | 全 Main 亲和；self_info capability 空＝公开免授权 |
| 窗口状态 | `window.get_state/apply_state` | `runtime_window_state.cpp` | 文件形状＝StateStore 键 `window.<index>`；version 不符整体回落 |
| 无边框 | `window.set_drag_regions/start_drag/maximize/unmaximize` | `runtime_frameless.cpp` | capability 同名默认拒绝；`FramelessHit` 枚举"只追加不重排" |
| fs | `fs.read/write/write_atomic/stat/list` | `fs_commands.cpp` + 私有 `_guard/_io` | `FsOptions.roots` 空＝fail-closed 全拒（`fs_commands.h:43-54`）；写守卫 `if_exists/expect_mtime/expect_size`→Conflict（乐观并发）；`FsTemporaryScope` 对话框逐文件精确放行（`fs_scope.h:22-47`，上限 256 逐出最旧） |
| shell | `shell.execute/spawn/kill` | `shell_commands.cpp` + `_exec_{posix,win32}.cpp` | **永不拼 shell 命令行字符串**（数组传参）；`arg_template` 白名单匹配（`match_arg_template` 纯函数）；输出上限 256KiB、超时钳 600000ms |
| http | `http.fetch` | `http_commands.cpp` + `http_commands_url.cpp` | 传输层关自动跟随、命令层驱动跳转环（≤5 跳，每跳重做 origin 白名单校验）；非法 UTF-8 响应体＝Failed |
| hotkey | `hotkey.register/unregister/list` | `runtime_hotkey.cpp` | 命中统一 post 回 UI 线程（裁决点 A②） |
| autostart | `app.autostart_set/get` | `runtime_autostart.cpp` | 查询一律回读真状态 |
| about | `about.info/about.open` | `runtime_about.cpp` | URL 常量 `app://localhost/__fenestra/about.html` |

注册编排：`register_builtin_commands()`（`runtime_commands.cpp:8-28`）window→about→hotkey→autostart→window_state→frameless→shell→http，**必须先于窗口创建**（页面首帧即可调用）；shell/http 段未声明＝整体不注册（NotFound ≠ Forbidden，`runtime_http.cpp:14-19`）。

## 10. 可观测性与崩溃恢复

- **日志**（`log.h`）：`LogLevel/LogRecord{level,message,fields}/LogSink`；默认 stderr JSON Lines；`install_file_log_sink` 按大小滚动（默认 4MiB×3）；env `FNS_LOG_LEVEL`。
- **指标**（`metrics.h:12-32`）：进程级单例 `metrics()`，counter 只增 + gauge，`snapshot_json`。
- **崩溃**（`crash.h` + `crash.cpp`）：`install_crash_handler(app_id,dump_dir)` 写 `crash-<app_id>-<pid>.json`（Windows 额外 `.dmp` minidump，`crash.cpp:191-208`）；`CrashReport` 含 **recent_commands 最近 16 条**（`crash.h:38`，无锁环形槽 `crash.cpp:66-67`，信号处理器不加锁读取）；POSIX `signal()+raise(SIG_DFL)`（:313-333）、Windows `SetUnhandledExceptionFilter`（:415）；重启后 `Runtime::last_crash()` + 发布 `crash.recovered`。
- **诊断**（`diagnostic.h:27-55`）：三要素纪律；`report` 无条件落 JSONL + sink 非空转发前端，**可在平台回调线程直调**。
- **开发态**：`DevMetricsPanel`（`dev_metrics_panel.h`，`RuntimeConfig::dev_metrics_panel` 浮层）、`DevReloader`（`dev_reload.h`，`--no-vite` 时目录指纹轮询）。

## 11. 系统集成域

- **`SingleInstance`**（`single_instance.h`）：`InstanceState{Disabled,Primary,Secondary,Failed}`；`acquire()` 幂等、`listen(handler)`（**handler 在监听线程**，调用方切 UI 线程）、`forward(args)`、`release()`（幂等，可再 acquire）。实现分 `single_instance_{win32,posix}.cpp`（细节见 [04 §4.3](04-platform-layer.md)）。
- **外部事件管线**（`external_event.h` + `instance_runtime.cpp:216-297`）：`ExternalEvent{DeepLink,FileOpen,ArgvForward}` 按 kind 分桶缓冲（每类上限 32，**溢出丢最旧并告警不静默**）；kind→topic 映射 `deep_link.opened`（裸 URL）/`file.opened`/`instance.forwarded`（JSON 数组）；目标窗选择＝最近聚焦且 open，否则最近创建的打开窗；`classify_instance_forward` 文件识别＝绝对路径 ∧ 扩展名 ∈（注册派生 ∪ openable_extensions），**皆空不识别（不猜）**。
- **系统快照**（`system.h`）：`platform_name()`、`SystemSnapshot`（主题轮询收敛跨平台差异）、`MonitorInfo`（物理像素 + work_*，后端答不上保持 0 如实回落）、`parse_deep_link/deep_link_from_arguments`、`SystemWatcher`（**回调在轮询线程**，可注入 sampler）。
- **无障碍**（`accessibility.h`）：`AccessibleRole`、`AccessibilitySupport` 六布尔、`AccessibilityPreferences`、注入脚本常量（写 `window.__fnsAccessibility` 与 `data-fns-*`）；轮询接线 `runtime_accessibility.cpp`（1000ms）。
- **菜单/托盘/通知/对话框/钥匙串**：`menu.h`（`MenuBuilder`、`validate_menu` 命令 id 全树唯一、`StandardEditCommand` 走原生编辑通道）；`tray.h`（`TrayIcon(Platform&)` 薄封装）；`notification.h`/`dialog.h`/`secret_store.h` 为**纯校验函数**（不访问系统 API，便于测试）。
- **状态与 i18n**：`StateStore`（`state.h:12-32`，JSON 文件 + 临时文件原子替换）；`Translator`（`i18n.h:11-31`，locale→fallback→key 回退链）。
- **版本**：`version.h` `kVersionMajor/Minor/Patch = 0.1.0`。

## 12. 插件域（概览）

- 进程内插件（`plugin.h`）：`kPluginAbiVersion=1`；宿主回调表 `PluginHost` 为**纯 C 结构**规避跨模块 C++ ABI；入口 `int(*)(uint32_t abi_version, const PluginHost*)`，abi 不符必须拒载；析构先摘命令再卸库（:48）。
- 进程宿主（`plugin_host.h:54-125`）：一实例＝一宿主进程+一插件；心跳超 3 周期视为不健康；宿主崩溃时挂起调用一律 `Status::Failed`，主进程不受影响。详见 [07 插件宿主](07-plugin-host.md)。

## 13. `src/kernel` 文件地图

| 文件组 | 内容 |
| ---- | ---- |
| `runtime.cpp` + 14 个 `runtime_*.cpp` | 组合根按域拆分（各文件职责见 §1 与 §9 表；`runtime_capabilities.cpp` 平台能力薄转发、`runtime_dialog.cpp` 线程守卫+转发、`runtime_menu.cpp` 菜单栏安装——**cocoa 空菜单也要装**，Cmd+Q 依赖 terminate key equivalent） |
| `command.cpp` / `command_executor.cpp` / `command_runtime.cpp` | 注册表 / 线程池状态机 / 生成物运行时 |
| `ipc_bridge.cpp` | WebView 桥 |
| `app.cpp` `event.cpp` `security.cpp` `asset.cpp` `csp.cpp` `url_policy.cpp` | 门面 / 事件总线 / 能力 / 资源 / CSP / URL 策略 |
| `config.cpp` `config_lexical.*` `config_binding.cpp` | TOML 解析（词法拆文件）/ RuntimeConfig 绑定 |
| `state.cpp` `window_state.cpp` `window_frameless.cpp` `i18n.cpp` | 键值状态 / 窗口几何 / 无边框命中 / 翻译 |
| `single_instance.*` `instance_runtime.cpp` `external_event`（头） `protocol_registration.cpp` `file_association.cpp` | 实例与深链接域 |
| `crash.cpp` `log.cpp` `log_file.cpp` `metrics.cpp` `diagnostic.cpp` `dev_reload.cpp` `dev_metrics_panel.cpp` | 可观测性与韧性 |
| `fs_commands*` `shell_commands*` `http_commands*` + `_exec/_url/_io/_guard` 私有件 | 内置命令集 |
| `plugin*.cpp` `plugin_host_transport_{posix,win32}.cpp` | 插件域 |
| `system.cpp` `system_monitors_macos.mm` `accessibility.cpp` `menu.cpp` `tray.cpp` `notification.cpp` `dialog.cpp` `clipboard.cpp` `secret_store.cpp` `hotkey.cpp` `about*.cpp` | 系统集成 |
| 私有头：`json_text.h` `payload_guard.h` `fs_scope.cpp/h` 等 | 内核内部复用件 |
