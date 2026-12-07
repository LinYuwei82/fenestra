# 02 Kernel Layer (include/fns/kernel + src/kernel)

> The kernel is the body of the framework: composition root, command execution, events, security, assets, configuration, crash recovery, and OS integration all live here. Platform differences enter only through the `platform.h` abstraction.

## 1. Composition root `Runtime` (`include/fns/kernel/runtime.h`)

Positioning comment (runtime.h:43-44): "Composition root: owns the platform, windows, WebViews, and subsystems; responsible only for wiring and lifecycle. Multi-window support: each window has its own WebView and IPC bridge, sharing commands/events/security policy".

- Constructor `Runtime(RuntimeConfig, unique_ptr<Platform>)` (:47), copying disabled; the `App` facade (`app.h:10`) does only one-line-per-method thin forwarding, its sole member being `Runtime runtime_` (`app.h:47`, `src/kernel/app.cpp:8-49`).
- Lifecycle: `initialize()` (:54) → `create_window()` (:58) → `run()` / `quit()` (:61-62).
- Accessors: `commands()/events()/security()/assets()/platform()/about()/fs_temporary_scope()` (:65-78).
- Window management: `window()/webview()/ipc()/window_count()/window_at()/webview_at()` (:89-96), `focus_window/set_window_parent/set_window_modal/close_window` (:103-109), `set_window_dirty` (:114).
- Event delivery `deliver_topic_to_window(index, topic, payload)` (:119-120, **must run on the platform UI thread**; Worker commands hop via `platform().post`).
- Single instance: `claim_instance()/instance_state()/release_single_instance()` (:130/:133/:139; release yields the way for updater relaunch — the Windows CreateProcessW race requires releasing first).
- External events: `enable_deep_link_events()/enable_file_open_events()/take_pending_documents()/take_pending_external_events()` (:138-154).
- OS integration: `tray()/notify()/six clipboard ops/eval_script/export_pdf/set_file_drop_handler/perform_standard_edit` (:157-182), `show_file_dialog` (:189, **must be on the UI thread**, misuse returns `WrongThread`), `set_secret/secret/delete_secret` (:221-223), `set_menu_bar` (:227), five accessibility methods (:232-241), hotkeys (:245-256), autostart (:260-270, **always re-reads real state, never caches in memory**).
- Resilience: `last_crash()` (:211), `restart_webview(index)/webview_restart_count` (:215-218).

### 1.1 WindowSlot and destruction discipline

The private `WindowSlot` (runtime.h:274-293) = `{window, webview, ipc, metrics_panel}` four unique_ptrs + `last_url/last_html/title/accessibility/restarts/dirty/closed`. Two hard rules:

- **Teardown order**: metrics panel → IPC bridge → WebView → window (comment at :273; implemented by `detach_window_slot`, `runtime_window.cpp:303-316`).
- **closed tombstone**: the slot vector must never erase; closing only sets the `closed` flag to keep window indices stable (:289-292).

The `Runtime` member declaration order is itself the destruction contract (runtime.h:412-471, per-member comments):

| Member | Constraint |
| ---- | ---- |
| `ui_thread_id_` (:415) | the thread that created Runtime = the legal thread for windows/dialogs |
| `executor_` (:417) | **must stop before the window slots**, so callbacks never land on a destroyed IPC bridge |
| `about_` (:420) | constructed before `assets_`, destroyed after it (the asset wrapper holds references) |
| `assets_` (:422) | declared before `windows_` (WebViews can still safely read assets during destruction) |
| `window_teardown_alive_` / `hotkey_alive_` | `shared_ptr<atomic<bool>>` tokens: teardown blocks queued on the main thread must not touch `this` after Runtime is destroyed |
| `tray_` (:447), `single_instance_` (:450), accessibility watcher (:471) | rely on "declared last, destroyed first": stop threads/callbacks before the platform is destroyed |

For the 20 steps of `initialize()`, the internal order of `add_window/attach_webview`, and the reasons, see §2 below (also the inline comments in `runtime.cpp:117-369`).

## 2. Configuration system

### 2.1 `RuntimeConfig` (`runtime_config.h`, split out of runtime.h to respect the 500-line gate)

- `AccessibilityOptions` (:23-29): name/webview_name/role/tab_cycle.
- `QuitGuardOptions` (:39-59): framework-level exit interception (find dirty windows → activate → confirm → force re-entry); mutually exclusive with and takes priority over `intercept_app_quit` (:33-38); without a `save` callback the three-way choice degrades to a two-way one.
- Key `RuntimeConfig` fields (:61-163): `window/start_url/start_html/asset_root/asset_provider`; `dev_reload` (env `FNS_DEV_ASSETS`/`FNS_DEV_RELOAD`); CSP fields (`allowed_connect_origins`, `strict_csp` ← env `FNS_STRICT_CSP`); `webview_auto_restart=true`/`webview_max_restarts=3`; `ipc_workers=0` (0 = hardware concurrency clamped to 2..8); single instance/deep link/`openable_extensions`/`activate_on_forward`; `exit_on_last_window_closed=true`; crash fields; `app_id`/`webview_user_data_dir`; window state persistence; `ShellConfig shell`/`HttpConfig http` (**"not declared = the command surface does not exist"**).

### 2.2 `Fenestra.toml` declarative config (`config.h` + `config_binding.h`)

- `parse_app_config` (config.h:175) parses a TOML subset (including table-array headers `[[shell.allowed]]`, `config.cpp:66-80`).
- Errors carry line numbers: `ConfigError{kind,line,message}`, `ConfigErrorKind{Syntax,InvalidValue,UnknownSection,UnknownKey,MissingRequired}` (:14-29); an unreadable file returns a Syntax error at line 0 (`config_binding.h:12`).
- Section structure: `PermissionConfig/PackageConfig/UpdateConfig/ShellConfig/HttpConfig/PluginConfig/HostConfig/InstanceConfig/CrashConfig/WebViewConfig/RuntimeTuning` → aggregate view `AppConfig` (:32-171).
- Binding: `load_app_config` (config_binding.h:12) + `apply_runtime_options` (:18, applies only window/security/instance/crash/runtime fields plus identity and the WebView directory) + `apply_permission_options` (:23, applied afterwards so later `security()` calls can still override). Implementation `config_binding.cpp:25-64`, including `start_url = "app://localhost/" + entry`.

## 3. Window and WebView abstractions

### 3.1 `Window` (`window.h:36-143`)

- `WindowOptions` (:16-27): title / 1280x800 client-area pixels / resizable / frameless / transparent.
- Basics: `show/hide/close/is_open/set_title/client_size/get_state` (:40-58, state in physical pixels anchored to the primary screen origin).
- Non-virtual unified entry `apply_state()` (:64, implemented in `src/kernel/window_state.cpp`: `clamp_window_state` first, then the protected `apply_state_raw`).
- Three callback hooks (comments include dogfood precedents): `set_close_request_handler` (:69-76, suspends the native close, fires exactly once on the UI thread, not calling close() cancels it), `set_focus_handler` (:80), `set_closed_handler` (:84, exactly once on real close).
- Parent-child/modal (:87-96), accessibility name/role default to NotSupported (:100-109), frameless `set_drag_regions/start_drag/maximize/unmaximize` (:115-126, drag_regions has replace semantics).

### 3.2 `WebView` (`webview.h`)

- Callback type family (:18-44): `NavigationCallback / MessageCallback (Base64 frame text) / CrashCallback / EvalResult / PdfExportResult / FileDropCallback`.
- Pure virtual: `load_url/load_html/eval/resize/on_navigation_completed/on_message/post_text/set_asset_provider` (:52-121; **the provider must outlive the WebView**).
- Optional default implementations: `eval_with_result` (:60), `export_pdf` (:68, after acceptance the callback fires exactly once), `set_file_drop_handler` (:76), `perform_standard_edit` (:82), `print` (:88, defaults to injecting `window.print()`), `on_crashed` (:109), `on_diagnostic` (:114, **callbacks may arrive on the platform callback thread; implementations switch threads themselves**), three accessibility methods (:124-137).

## 4. Command system (three tiers)

### 4.1 Registry `CommandRegistry` (`command.h`)

- `enum class ExecOn { Main, Worker }` (:24); `CommandHandler = function<CommandResult(string_view payload)>` (:86, **wire-format text in, text out**).
- `CommandDescriptor` (:93-110): `name / capability / exec_on(default Worker) / timeout_ms=30000 / one_way / serial (same-name serialization) / interactive (timeout-exempt but still cancellable) / sync_ok (allowed to run synchronously on the IPC/UI thread)`.
- `CommandError{Status code; std::string detail}` (:27-33) → `CommandResult = expected<string, CommandError>` (:36); **single error-envelope construction point** `make_error_envelope(code, detail)` (:91, implemented `command.cpp:80-87`, detail is json_escaped there).
- Command context: `CommandContext{Runtime*, optional<size_t> window_index, std::stop_token cancel}` (:47-53, **cooperative cancellation**); thread-local origin `current_command_window_index()` (:40); RAII installers `CommandContextScope`/`CommandWindowScope` (:61-83).
- `CommandRegistry` (:113-154): `add` (duplicate names rejected), `find` (stable pointers — backed by `std::map` with node-address stability, comment :147-148), `invoke(name,payload,source_window,cancel)`, `set_runtime(Runtime*, Platform*)` (:135, the platform pointer doubles as the UI-thread marshaling criterion for Main commands), `mutable std::shared_mutex` (:153).
- Main marshaling (`command.cpp:121-164`): calling a Main command from another thread = `promise/future + platform->post`; on the UI thread a `CommandWindowScope` first pins the source window to prevent cross-contamination; direct invocation when already on the UI thread avoids self-deadlock. The handler is copied inside the lock so handlers may re-enter the registry.

### 4.2 cmdgen generated-artifact runtime (`include/fns/command_runtime.h`, namespace `fns`)

- `Value` (:22-68): internally stores valid JSON text + an error flag + a json_text flag; **64-bit integers are emitted as quoted strings** to avoid JS 2^53 precision loss (:42-48).
- `Value::View` (:71-104): zero-copy argument view; `require<T>(key)` supports only string/int/bool/double (static_assert), missing keys or type mismatches throw `runtime_error`, uniformly converted to Failed by `CommandRegistry::invoke` (comment :76-77).
- `CommandEntry` (:107-117): static command-table entry, **field order strictly matches the cmdgen-generated initializer list**.
- `Codec<T>::from(Value::View)` (:121-124): struct-parameter decoding entry (the return side is aggregated by the generator's serializers).
- Implementation `command_runtime.cpp`: strict whole-document JSON validation (:41-63), hand-written `require_int` scanner (:151-181), `require_double` switched to strtod because Apple libc++ lacks floating-point `from_chars` (:223-230); depends on the private `src/kernel/json_text.h`.

### 4.3 Executor `CommandExecutor` (`command_executor.h/.cpp`)

- State machine `CommandState{Pending,Running,Responded,Failed,Cancelled,TimedOut}` (h:19-26): Cancelled/TimedOut can occur in either Pending or Running, and **late results are always discarded**.
- `submit(id,name,job,timeout_ms,serial,sink)` / `cancel(id)` / `state(id)` / `pending_count()` (regression criterion: back to 0 after terminal states, :63-65) / `stop()` / `wait_idle(timeout)` (confirm no task is still running old plugin code before hot reload, :70-72).
- `CommandOutcomeSink` comment (:35-38): **may fire on the timer thread or a worker thread; the caller is responsible for hopping back to the UI thread**.
- Implementation (`command_executor.cpp:61-411`): N `worker_loop`s + 1 `timer_loop`; default worker count `clamp(hardware_concurrency,2,8)` (:53-57); same-name serial occupation enters `serial_lanes_` (:149-158), queued serial tasks are also timeout-bound (:166-168); a separate `--running_` counter pairs with `wait_idle` (:261-266: after timeout/cancellation the handler may still run, hot reload must wait for it); timeouts are batch-processed with `request_stop()` per item outside the lock (:317-327, **timeouts also trigger cooperative cancellation**); `cancel` takes a shared_ptr copy before erase (:181-183). The executor has zero platform dependencies and is unit-testable standalone.

## 5. IPC bridge `KernelIpcBridge` (`src/kernel/ipc_bridge.cpp`)

Factory `make_kernel_ipc_bridge(commands, security, events, webview, executor*, post_to_ui, window_index, runtime*)` (`ipc.h:60-63`). Flow numbering:

1. `handle(raw)` (:124-147): decode failure → `reject()` (`ipc.bad_request` metric + Error frame `{"code":"bad_request"}`); `Cancel` frame → `executor_->cancel(id)`; anything other than Invoke is rejected.
2. `handle_invoke` (:149-178): unregistered → NotFound; non-empty capability denied → Forbidden + `Diagnostic::forbidden` as detail; `record_recent_command` (:164, the crash report reconstructs context from it); Worker and not sync_ok → `submit_worker`, otherwise run inline on the current thread.
3. `submit_worker` (:181-232): the job restores the full source context on the worker thread via `CommandContextScope`; handler exceptions uniformly convert to Failed; the sink double-checks `alive_` + hops back to the UI via `post_to_ui`.
4. `send_outcome` (:234-257): Responded → Response frame; Failed → Error frame; Cancelled → `"cancelled"`; TimedOut → `"timed_out"` + `ipc.timeout` metric.
5. `send_frame` (:276-290): the frame buffer must be stack/local (worker and main threads call concurrently) → Base64 → `post_text`.
6. Destructor (:54-57): `alive_->store(false)`, late callbacks exit on their own.

`IpcBridge` interface conventions (`ipc.h:35-52`): `emit_event` = publish to EventBus + push to the page; `send_event` = push the frame only (the caller publishes to EventBus once); implementations must hop delivery onto the UI thread with a liveness flag; `emit_diagnostic` only publishes + pushes the frame (JSONL is the job of `Diagnostic::report`).

## 6. Error model master table

| Layer | Type | Location |
| ---- | ---- | ---- |
| Kernel unified status codes | `Status{Ok,NotSupported,InvalidArgument,NotFound,Forbidden,WrongThread,Failed,Conflict}` (**append-only, never reorder**, comment :9-11) | `status.h:12-21` |
| Stable textual names | `status_name()` → `"ok"/…/"conflict"`, shared by logs and IPC Error frames | `status.h:24-44` |
| Unified result | `Result<T> = std::expected<T, Status>` | `status.h:47-48` |
| Command layer | `CommandError{Status,detail}` / `make_error_envelope` | `command.h:27-36, 91` |
| Wire-format extra codes | the textual names above + `"cancelled"/"timed_out"/"bad_request"` | `ipc_bridge.cpp:246-251` |
| cmdgen runtime | `fns::Error{message}`; `Value::error` emits `{"error":…}` | `command_runtime.h:13-15` |
| Frame layer | `ipc::Errc` seven values | `include/fns/ipc/error.h:8-16` |
| Configuration | `ConfigError{kind,line,message}` | `config.h:14-29` |
| Diagnostic wording discipline | three elements (what happened + the concrete value + which field to change), unified via `Diagnostic::forbidden/navigation_intercepted/csp_violation/asset_miss` | `diagnostic.h:9-55` |
| Exception policy | handler throws → Failed + digest (same wording in three places: command.cpp:62-76 / ipc_bridge.cpp:203-211 / command_executor.cpp:251-260) | — |

## 7. Events and security

- **`EventBus`** (`event.h`): `subscribe` returns a non-zero `SubscriptionId` (0 reserved as invalid), plus `unsubscribe/publish/subscriber_count`. Implementation (`event.cpp:31-50`): **copies the handler list under the lock, calls outside it** (allowing unsubscribe from within a callback); a single subscriber's exception is swallowed.
- **`CapabilityPolicy`** (`security.h:12-31`): `allow/deny/is_allowed/set_default`; **deny by default** (`default_allowed_=false`); implementation (`security.cpp:10-32`) makes allow/deny mutually exclusive, decision order deny > allow > default. Capability names share the command/domain naming (e.g. `fs.read`); on denial the Error frame carries a `{"code":"forbidden","detail":…}` remediation hint.

## 8. Assets and CSP

- `AssetProvider::load(path)→optional<string>` (`asset.h:21`); `asset_path_from_url` (:27) parses `app://` and rejects `..`/backslashes/drive letters; `make_directory_asset_provider` / `make_memory_asset_provider` (:33-37); `load_asset_or_404` (:42-44, site `404.html` fallback + `asset.miss` event).
- Implementation (`asset.cpp`): per-asset cap `kMaxAssetBytes=64MiB` (:15); `normalize_logical` (:87-116); logical paths are interpreted as UTF-8 to avoid Windows ANSI code-page corruption (:118-122); directory-style URLs fall back to `index.html` (:135-141).
- CSP (`csp.h`): `kDefaultCsp` (:13-16), `kDevLoopbackCsp` (:20-26, relaxed only for loopback), `select_content_security_policy` (:36), `inject_csp_meta` (:49), decorator `make_csp_asset_provider` (:52-53).
- Asset wrapper chain (`runtime.cpp:163-164`): original provider → `make_about_asset_provider` (`__fenestra/about.*` framework routes take priority, `about.h:152-153`) → `make_csp_asset_provider`.
- `AboutService` (`about.h:118-140`): `set_*` restricted to before initialize; `info()/page_html()` thread-safe; `AboutAction.command|handler` mutually exclusive choice.

## 9. Built-in command set

| Domain | Commands | Key files | Discipline |
| ---- | ---- | ---- | ---- |
| window | `window.self_info/close/app.quit/window.set_dirty` | `runtime_window.cpp:56-114` | all Main affinity; empty capability on self_info = public, no grant needed |
| window state | `window.get_state/apply_state` | `runtime_window_state.cpp` | file shape = StateStore key `window.<index>`; version mismatch falls back wholesale |
| frameless | `window.set_drag_regions/start_drag/maximize/unmaximize` | `runtime_frameless.cpp` | same-name capability, deny by default; the `FramelessHit` enum is "append-only, never reorder" |
| fs | `fs.read/write/write_atomic/stat/list` | `fs_commands.cpp` + private `_guard/_io` | empty `FsOptions.roots` = fail-closed, reject everything (`fs_commands.h:43-54`); write guards `if_exists/expect_mtime/expect_size` → Conflict (optimistic concurrency); `FsTemporaryScope` grants per-file precision for dialog picks (`fs_scope.h:22-47`, cap 256, evicts oldest) |
| shell | `shell.execute/spawn/kill` | `shell_commands.cpp` + `_exec_{posix,win32}.cpp` | **never builds shell command-line strings** (argument arrays); `arg_template` whitelist matching (pure function `match_arg_template`); output cap 256KiB, timeout clamped to 600000ms |
| http | `http.fetch` | `http_commands.cpp` + `http_commands_url.cpp` | transport disables auto-follow, the command layer drives the redirect loop (<=5 hops, origin-whitelist re-checked per hop); invalid UTF-8 response body = Failed |
| hotkey | `hotkey.register/unregister/list` | `runtime_hotkey.cpp` | hits uniformly post back to the UI thread (adjudication point A-two) |
| autostart | `app.autostart_set/get` | `runtime_autostart.cpp` | queries always re-read real state |
| about | `about.info/about.open` | `runtime_about.cpp` | URL constant `app://localhost/__fenestra/about.html` |

Registration orchestration: `register_builtin_commands()` (`runtime_commands.cpp:8-28`) window→about→hotkey→autostart→window_state→frameless→shell→http, **must precede window creation** (callable from the page's first frame); a missing shell/http section = nothing registered (NotFound ≠ Forbidden, `runtime_http.cpp:14-19`).

## 10. Observability and crash recovery

- **Logging** (`log.h`): `LogLevel/LogRecord{level,message,fields}/LogSink`; stderr JSON Lines by default; `install_file_log_sink` size-based rolling (default 4MiB×3); env `FNS_LOG_LEVEL`.
- **Metrics** (`metrics.h:12-32`): process-level singleton `metrics()`, append-only counters + gauges, `snapshot_json`.
- **Crash** (`crash.h` + `crash.cpp`): `install_crash_handler(app_id,dump_dir)` writes `crash-<app_id>-<pid>.json` (Windows additionally a `.dmp` minidump, `crash.cpp:191-208`); `CrashReport` includes **the 16 most recent commands** (`crash.h:38`, lock-free ring slots `crash.cpp:66-67`, read without locking from the signal handler); POSIX `signal()+raise(SIG_DFL)` (:313-333), Windows `SetUnhandledExceptionFilter` (:415); after restart `Runtime::last_crash()` + publishes `crash.recovered`.
- **Diagnostics** (`diagnostic.h:27-55`): three-element discipline; `report` unconditionally writes JSONL + forwards to the frontend when a sink exists, **callable directly from platform callback threads**.
- **Development mode**: `DevMetricsPanel` (`dev_metrics_panel.h`, overlay via `RuntimeConfig::dev_metrics_panel`), `DevReloader` (`dev_reload.h`, directory-fingerprint polling under `--no-vite`).

## 11. OS-integration domains

- **`SingleInstance`** (`single_instance.h`): `InstanceState{Disabled,Primary,Secondary,Failed}`; `acquire()` idempotent, `listen(handler)` (**handler runs on the listener thread**, caller hops to the UI thread), `forward(args)`, `release()` (idempotent, re-acquirable). Implementation split across `single_instance_{win32,posix}.cpp` (details in [04 §4.3](04-platform-layer.md)).
- **External event pipeline** (`external_event.h` + `instance_runtime.cpp:216-297`): `ExternalEvent{DeepLink,FileOpen,ArgvForward}` buffered per kind (cap 32 each, **on overflow drops the oldest and warns, never silent**); kind→topic mapping `deep_link.opened` (bare URL) / `file.opened` / `instance.forwarded` (JSON array); target-window choice = most recently focused and open, else the most recently created open window; `classify_instance_forward` file recognition = absolute path ∧ extension ∈ (registration-derived ∪ openable_extensions), **recognizes nothing when both sets are empty (no guessing)**.
- **System snapshot** (`system.h`): `platform_name()`, `SystemSnapshot` (theme polling converges cross-platform differences), `MonitorInfo` (physical pixels + work_*, stays 0 with honest fallback when the backend cannot answer), `parse_deep_link/deep_link_from_arguments`, `SystemWatcher` (**callbacks on the polling thread**, injectable sampler).
- **Accessibility** (`accessibility.h`): `AccessibleRole`, `AccessibilitySupport` six booleans, `AccessibilityPreferences`, injection-script constants (writes `window.__fnsAccessibility` and `data-fns-*`); polling wiring in `runtime_accessibility.cpp` (1000ms).
- **Menu/tray/notification/dialog/keychain**: `menu.h` (`MenuBuilder`, `validate_menu` enforces command-id uniqueness across the whole tree, `StandardEditCommand` uses the native edit channel); `tray.h` (`TrayIcon(Platform&)` thin wrapper); `notification.h`/`dialog.h`/`secret_store.h` are **pure validation functions** (no system API access, easy to test).
- **State and i18n**: `StateStore` (`state.h:12-32`, JSON file + atomic temp-file replacement); `Translator` (`i18n.h:11-31`, locale→fallback→key chain).
- **Version**: `version.h` `kVersionMajor/Minor/Patch = 0.1.0`.

## 12. Plugin domain (overview)

- In-process plugins (`plugin.h`): `kPluginAbiVersion=1`; the host callback table `PluginHost` is a **pure C struct** to sidestep cross-module C++ ABI; entry signature `int(*)(uint32_t abi_version, const PluginHost*)`, ABI mismatch must refuse loading; destructor takes commands out before unloading the library (:48).
- Process host (`plugin_host.h:54-125`): one instance = one host process + one plugin; heartbeat missing for more than 3 periods counts as unhealthy; on host crash all pending calls return `Status::Failed`, the main process is unaffected. Details in [07 Plugin host](07-plugin-host.md).

## 13. `src/kernel` file map

| File group | Contents |
| ---- | ---- |
| `runtime.cpp` + 14 `runtime_*.cpp` | composition root split by domain (per-file duties in the §1 and §9 tables; `runtime_capabilities.cpp` thin-forwards platform capabilities, `runtime_dialog.cpp` thread guard + forwarding, `runtime_menu.cpp` menu-bar installation — **install even an empty menu on cocoa**, Cmd+Q relies on the terminate key equivalent) |
| `command.cpp` / `command_executor.cpp` / `command_runtime.cpp` | registry / thread-pool state machine / generated-artifact runtime |
| `ipc_bridge.cpp` | WebView bridge |
| `app.cpp` `event.cpp` `security.cpp` `asset.cpp` `csp.cpp` `url_policy.cpp` | facade / event bus / capability / assets / CSP / URL policy |
| `config.cpp` `config_lexical.*` `config_binding.cpp` | TOML parsing (lexer split into its own file) / RuntimeConfig binding |
| `state.cpp` `window_state.cpp` `window_frameless.cpp` `i18n.cpp` | key-value state / window geometry / frameless hit-testing / translation |
| `single_instance.*` `instance_runtime.cpp` `external_event` (header) `protocol_registration.cpp` `file_association.cpp` | instance and deep-link domain |
| `crash.cpp` `log.cpp` `log_file.cpp` `metrics.cpp` `diagnostic.cpp` `dev_reload.cpp` `dev_metrics_panel.cpp` | observability and resilience |
| `fs_commands*` `shell_commands*` `http_commands*` + `_exec/_url/_io/_guard` private files | built-in command set |
| `plugin*.cpp` `plugin_host_transport_{posix,win32}.cpp` | plugin domain |
| `system.cpp` `system_monitors_macos.mm` `accessibility.cpp` `menu.cpp` `tray.cpp` `notification.cpp` `dialog.cpp` `clipboard.cpp` `secret_store.cpp` `hotkey.cpp` `about*.cpp` | OS integration |
| Private headers: `json_text.h` `payload_guard.h` `fs_scope.cpp/h` etc. | kernel-internal reusable pieces |
