# Fenestra API Reference

[Chinese version](../api.md) — the source of truth. Executable content on this page is
single-sourced through `docs/_shared/snippets/api/` and never inlined.

This document lists the public API by header. All kernel types live in `fns::kernel`, the frame
protocol in `fns::ipc`, the command runtime in `fns`, the optional v2 update module in
`fns::updater` (`-DFENESTRA_ENABLE_UPDATER=ON`) and the archived v1 module in
`fns::updater_back` (`-DFENESTRA_ENABLE_UPDATER_BACK=ON`, a rollback position only). The default build
compiles only the kernel and platform layers.

## 1. Quick start

--8<-- "_shared/snippets/api/app-quickstart.txt"

`App` is a thin facade over `Runtime`; use `Runtime` directly when you need multiple windows, the
tray, the clipboard and similar capabilities.

## 2. Base types (`fns/kernel/status.h`)

--8<-- "_shared/snippets/api/status-types.txt"

When a platform backend does not implement a capability it returns `NotSupported` uniformly, so
callers do not need to branch on platform.

## 3. Composition root (`fns/kernel/runtime.h`, `app.h`)

### RuntimeConfig

| Field | Type | Notes |
| ---- | ---- | ---- |
| `window` | `WindowOptions` | Main window size, title, resizability |
| `exit_on_last_window_closed` | `bool` | Whether the last window closing exits the main loop, default `true`; tray-resident applications may set `false` |
| `intercept_app_quit` | `bool` | Compatibility mode: on macOS application-level quit only publishes `app.quit_requested`; default `false`; when set together with `quit_guard` the latter wins |
| `quit_guard` | `QuitGuardOptions` | Framework-provided default quit confirmation flow, `enabled` defaults to `false`; once `save` is registered the dialog is a three-way "save / don't save / cancel", otherwise it degrades to two-way; on macOS it covers Cmd+Q and other ordinary quit paths, on Windows it covers the cancellable `WM_QUERYENDSESSION` |
| `guard_session_end` | `bool` | Whether system session end reuses the `quit_guard` dirty check and confirmation dialog, default `true`; when disabled only `app.session_end` is published and Windows Query passes by default |
| `app_id` / `webview_user_data_dir` | `std::string` | Application identifier and WebView2 user-data-dir override; when `app_id` is empty the fallback order is `crash_app_id`, then `fenestra` |
| `about` | `AboutOptions` | About page branding, version, update status, extra fields, links/actions and a custom page; the default about page opens even when unset |
| `start_url` / `start_html` | `std::string` | First-screen target; HTML takes precedence over URL |
| `asset_root` | `std::filesystem::path` | Directory asset root; when non-empty a directory asset provider is assembled |
| `asset_provider` | `std::shared_ptr<AssetProvider>` | Custom asset provider, takes precedence over `asset_root` |
| `dev_reload` | `bool` | Reload when the asset directory fingerprint changes (`FNS_DEV_RELOAD` also works) |
| `content_security_policy` | `std::string` | CSP for `app://` HTML, default `kDefaultCsp` |
| `allowed_connect_origins` | `std::vector<std::string>` | `connect-src` external-origin allow-list, default empty; only exact http/https origins are accepted |
| `strict_csp` | `bool` | Force the production CSP (no relaxation even in dev mode); the `FNS_STRICT_CSP` environment variable has the same effect |
| `csp_inline_html` | `bool` | Whether to inject a CSP meta tag into inline HTML, default off |
| `dev_metrics_panel` | `bool` | Overlay live metrics per window |
| `webview_auto_restart` | `bool` | Rebuild the WebView after a renderer crash, on by default |
| `webview_max_restarts` | `unsigned` | Per-window rebuild cap, default 3, guarding against crash loops |
| `ipc_workers` | `unsigned` | Worker command pool size; 0 means 2..8 derived from hardware concurrency |
| `single_instance_id` | `std::string` | Enables single instance when non-empty; the second process forwards its command line and exits |
| `startup_args` | `std::vector<std::string>` | Startup command line (normally from `argv`), forwarded to the first instance on a second launch |
| `deep_link_scheme` | `std::string` | Deep-link scheme (e.g. `fenestra`); when non-empty URLs are parsed and published as `deep_link.opened` |
| `openable_extensions` | `std::vector<std::string>` | Openable file extensions (case- and leading-dot-insensitive): on Windows/Linux, when an absolute path in a cold start or a forwarded second instance matches this list, the framework derives `file.opened` automatically; merged with the in-process `register_file_association` list as the primary source; when both are empty no file is recognised (nothing is guessed) and only `instance.forwarded` is published for the application to parse itself |
| `activate_on_forward` | `bool` | Whether to activate the main window after receiving a forwarded command line, on by default |
| `accessibility` | `AccessibilityOptions` | Accessible name/role, WebView name and tab focus cycle applied at startup |
| `forward_accessibility_preferences` | `bool` | Inject screen-reader / high-contrast / reduce-motion preferences into the WebView, on by default |
| `crash_handler_enabled` | `bool` | Install the global crash handler, on by default |
| `crash_dump_dir` | `std::filesystem::path` | Crash report directory; when empty only stderr is written, no file |
| `crash_app_id` | `std::string` | Application identifier in crash reports, default `fenestra`; empty disables the handler |
| `crash_app_version` | `std::string` | Application version in crash reports; empty falls back to the kernel `kVersionString` |

A non-empty `FNS_DEV_ASSETS` environment variable overrides `asset_root` / `asset_provider`, which
is convenient for frontend hot debugging.

`allowed_connect_origins` is validated by `normalize_connect_origin` before being appended to
`connect-src`: paths, query strings, credentials, wildcards, IPv6 and invalid ports are rejected;
invalid entries are ignored silently. An empty list keeps `connect-src 'self'`.

The external-origin allow-list and navigation interception share one URL policy engine in
`fns/kernel/url_policy.h`: `parse_url` normalises scheme/host/port, `normalize_connect_origin`
validates the CSP allow-list, and `should_open_in_system_browser` makes the navigation decision.
Both places therefore always agree on "what counts as an external address" and "what counts as
loopback".

Navigation policy: non-loopback `http(s)` addresses plus `mailto:` / `tel:` are handed to the
system browser (Windows `NavigationStarting`, Linux `decide-policy`, macOS
`decidePolicyForNavigationAction`); `app:`, `about:`, `blob:`, `data:`, `file:` and loopback dev
addresses stay in the application. `target="_blank"` / `window.open` go through
`NewWindowRequested` on Windows: external links are handed to the system browser, everything else
is blocked (`Handled=TRUE`). On an asset miss, `load_asset_or_404` falls back to `404.html` at the
site root; if that page does not exist a plain 404 text is returned. When the Windows main
document falls back to the 404 page, `NavigationCompleted.IsSuccess=false` (HTTP 404) is corrected
to success so the application does not misread the load as a failure.

Two boundary notes: navigations initiated by the host (for example native code calling
`WebView::load_url`) are not handed to the system browser — that is intentional; only in-page user
navigations follow the external-link policy. `app://` has no sub-page base-path semantics: assets
are always resolved against the asset root, which is a known limitation; mounting the application
under a URL prefix and then using root-relative paths is not supported.

### Runtime

| Method | Notes |
| ---- | ---- |
| `bool initialize()` | Creates the main window, WebView, IPC bridge and asset provider |
| `Window* create_window(const WindowOptions&, std::string_view start_url = {})` | Adds a window; the returned pointer is valid for the Runtime lifetime |
| `int run()` / `void quit()` | Enter/exit the platform main loop; `run()` returns non-zero when uninitialized. `quit()` may be called directly from any thread: loop already running = stop the loop (windows are not destroyed), not yet running = set a flag and the subsequent `run()` returns 0 immediately; fire-and-forget, it does not synchronously wait for delivery (same contract on all three real backends, dogfood #22) |
| `commands() / events() / security() / assets() / platform()` | Subsystem accessors; `events()` is usable before `initialize` for subscribing to startup events such as `crash.recovered` / `deep_link.opened` |
| `window() / webview() / ipc()` | The first window and its attached objects |
| `window_count() / window_at(i) / webview_at(i)` | Multi-window access, out of range returns `nullptr` |
| `set_window_title(i, title)` | Updates both the platform window title and the Runtime cache; `quit_guard` window names and crash diagnostics use the latter; out of range returns false |
| `focus_window(i) / set_window_parent() / set_window_modal()` | Focus and z-order; Runtime records the most recently focused window as the target for external opens |
| `deliver_topic_to_window(i, topic, payload)` | The EventBus still publishes once, and the event is additionally sent only to the IPC bridge of the given window; out of range publishes EventBus only. Must be called on the platform UI thread (Worker commands re-post via `platform().post`); shared by application-layer flushes (e.g. update save confirmation) and kernel external events |
| `close_window(i)` | Closes the given window (bypassing `window.close_requested` interception); out of range returns false |
| `claim_instance() / instance_state()` | Single-instance decision: `Primary` continues startup, `Secondary` has forwarded its command line and should exit 0 directly, `Disabled` means not configured |
| `release_single_instance()` | Gives way before relaunch (`external-events.md` §13.1): stop listening + release the lock, idempotent, and a later `claim_instance()` can compete again. On Windows `CreateProcessW` requires giving way first (the new process would hit a live mutex and be misclassified as Secondary); POSIX releases naturally via execv + `FD_CLOEXEC`, but the unified rule is still to release first. If you continue running after giving way without relaunching, single-instance protection is absent and the listener is not restored automatically |
| `enable_deep_link_events()` | Installs the platform-native deep-link entry (macOS AppleEvent; runtime URLs arrive directly at `deep_link.opened`); `NotSupported` on Windows/Linux is a design boundary — protocol launch starts a second instance and the deep-link URL is parsed via single-instance forwarding on the command line (`instance.forwarded` → `deep_link.opened`), so no native listener is needed; requires `single_instance_id` to be configured, otherwise the second launch becomes its own process and the URL is lost |
| `enable_file_open_events()` | Installs the platform-native file-open entry (macOS `kAEOpenDocuments`; Finder double-click / `open -a` arrive directly at `file.opened`); `NotSupported` on Windows/Linux is a design boundary — double-clicking a document starts a second instance, the path travels with `startup_args` through single-instance forwarding, and absolute paths matching `openable_extensions` / registered file associations are classified by the framework and published as `file.opened` targeted at one window (with empty extension lists nothing is recognised and only `instance.forwarded` is sent); calling before `initialize()` is recommended |
| `take_pending_documents()` | Drains documents buffered during startup (array of absolute paths) — a thin compatibility wrapper over `take_pending_external_events(FileOpen)`. Page listeners are usually registered later than the system delivers, so the frontend calls this once after ready; after draining, that category stops buffering and later documents only arrive via `file.opened` |
| `take_pending_external_events(kind?)` | Drains external events buffered during a cold start (deep links / file opens / forwarded batches); omitting `kind` means all categories. Each category independently follows "clear on read + drained flag", with a per-category buffer cap of 32 (overflow drops the oldest and logs an `external.pending_overflow` warning). See `docs/external-events.md` §4 |
| `about()` | About-page data and custom page service; see `AboutOptions` and the built-in commands below |
| `tray()` | Creates the platform tray icon on first call |
| `notify() / set_clipboard_text() / clipboard_text()` | System notifications and plain-text clipboard |
| `set_clipboard_html(html, plain_text = {}) / clipboard_html()` | HTML clipboard; when `plain_text` is non-empty the plain variant is written too |
| `set_clipboard_image_png(png) / clipboard_image_png()` | PNG image clipboard; an empty image is rejected outright |
| `eval_script(script, callback, index = 0)` | Runs a script and asynchronously returns `EvalResult{ok,value,error}`, where `value` is JSON text |
| `export_pdf(path, callback = {}, index = 0)` | Exports the page directly to a PDF path without a print dialog |
| `set_file_drop_handler(callback, index = 0)` | Registers the dropped-file callback; on Windows enabling takes over OLE drag and drop and also sends a `file_drop` JSON message to the page |
| `perform_standard_edit(command, index = 0)` | Runs a standard edit command (undo/cut/copy/paste/select all, etc.) |
| `show_file_dialog(options, callback, index = 0)` | File dialog (open / multi-select / save / choose directory); **must be called on the UI thread** — a Worker-thread call returns `false` and logs `dialog.wrong_thread`, so commands should be annotated `FNS_COMMAND_ARGS(thread = "main")`; invalid options, a missing window or an unsupported platform return `false` without invoking the callback; once accepted the callback fires exactly once on the platform UI thread, with `confirmed=false` on cancel. For diagnostics use the next row |
| `request_file_dialog(options, callback, index = 0)` | Diagnostic dialog entry returning `std::expected<void, CommandError>`: thread misuse yields the dedicated `wrong_thread` code (detail states the fix), invalid options or an empty callback `invalid_argument`, a missing window `not_found`, an unsupported platform `not_supported`, each with a three-part detail (what happened + concrete value + what to change). A Worker command waiting on the user pairs with `interactive = true` to be exempt from the timeout. On confirmation (`confirmed=true`) `result.paths` is registered entry by entry into `fs_temporary_scope()` before the application callback, see "per-file temporary dialog grants" |
| `dialog_supported()` | Whether the file dialog capability is available |
| `hotkey_supported() / register_hotkey(id, combo, on_hit) / unregister_hotkey(id) / hotkeys()` | Global hotkey registry (#8 WP1): UI-affine, registering off the UI thread returns `WrongThread`; hit callbacks and `hotkey.pressed` are both posted back to the UI thread; syntax, platform boundaries and the command plane are in §5 "Global hotkeys" |
| `autostart_supported() / set_autostart(enable, extra_args) / autostart_enabled()` | Autostart (#8 WP2): UI-thread gating (off-thread returns `WrongThread` / `nullopt`); `enabled()` always reads back the real registry / login item / desktop file state, never an in-memory cache; a successful `set` != the system will definitely launch (GPO/MDM can block it); semantics and command plane in §5 "Autostart" |
| `print_page()` | Prints the first window's page |
| `set_secret() / secret() / delete_secret()` | System keychain read/write; unsupported platforms return `false` / `nullopt` |
| `set_menu_bar(Menu) / menu_bar()` | Installs an application menu bar for all windows |
| `bool restart_webview(std::size_t index)` | Rebuilds the given window's WebView and reloads the last navigation target |
| `unsigned webview_restart_count(std::size_t index)` | Number of rebuilds that have happened |
| `last_crash()` | Most recent crash record left by the previous run (`CrashRecord{path, json}`), `nullopt` when disabled or none |
| `std::string_view content_security_policy() const` | The CSP actually in effect after initialization |
| `accessibility_support() / accessibility_preferences()` | Platform accessibility capabilities and the last system preference snapshot |
| `apply_accessibility(AccessibilityOptions, index = 0)` | Sets the window/WebView accessible name, role and tab focus cycle; returns `NotSupported` when unsupported |
| `focus_webview(index = 0)` | Moves keyboard focus into the WebView |
| `refresh_accessibility()` | Re-reads system preferences, publishes `accessibility.changed` and pushes to all WebViews |
| `about() / show_about_window() / refresh_about_window()` | About-page data, opening the window and re-rendering; see `AboutOptions` |
| `set_window_dirty(i, dirty) / window_dirty(i)` | Per-window dirty flags used by `quit_guard` and the synchronous confirmation in `app.session_end`; when an `is_dirty` callback is configured the callback wins |

Crash isolation: when the platform detects a renderer process exit it calls back
`WebView::on_crashed`, Runtime publishes `webview.crashed` (payload is the window index) and, when
configuration allows, rebuilds the WebView, IPC bridge and metrics panel on demand before reloading
the last navigation target; past `webview_max_restarts` only a `webview.restart_exhausted` log is
recorded and no further rebuild happens.

WebView rebuild: `restart_webview` destroys and rebuilds in the order "metrics panel -> IPC bridge
-> WebView", then reloads `last_url` / `last_html`. The Windows WebView2 environment is shared per
process, so on destruction all `remove_*` event handlers and the `app://` resource filter are
detached first, then the controller is `Close`d and interfaces released, to avoid accumulating
handles and `msedgewebview2` child processes across rebuilds. After a rebuild the old `webview()` /
`ipc()` pointers are invalid and must be fetched again.

Single instance: enabled when `single_instance_id` is non-empty. Windows uses a named mutex for
duplicate detection and listens on a named pipe; POSIX (Linux/macOS) uses a file lock in a temp
directory and listens on a UNIX domain socket. Later instances should exit 0 after forwarding
`startup_args` (`initialize` returns false for `Secondary` / `Failed` and creates no window; if you
do not call it explicitly, `initialize` calls `claim_instance` once automatically). The primary
instance activates the most recently focused live window on the UI thread according to
`activate_on_forward` (falling back to slot 0 when there is no focus record) and delivers
`instance.forwarded` (payload is the argument JSON array) to that window only. External events go
through one shared publishing pipeline (issue #6, design in `docs/external-events.md`): forwarded
arguments are first matched against `deep_link_scheme` to publish `deep_link.opened` (**one targeted
copy to the most recently focused window, no broadcast**), absolute paths matching the openable
extension list derive a batch of `file.opened`, and the raw argument batch is always preserved as
`instance.forwarded`. Deep links/documents carried by the first launch are published through the
same pipeline during `initialize` (no `instance.forwarded`); events before the page is ready enter
the pending buffer drained by `take_pending_external_events()`, and subscribers should register
before `initialize`. Runtime deep links exist only on macOS via `enable_deep_link_events()`
installing an AppleEvent handler; Windows/Linux have no runtime push and return `NotSupported`, so
deep links rely on the second launch's command-line forwarding (protocol registration is in
`protocol_registration.h`, dry-run by default).

File open: `enable_file_open_events()` registers the `kAEOpenDocuments` handler on macOS; Finder
double-click, dragging onto the Dock icon, or `open -a <App> file.md` all publish `file.opened`
(payload is a path JSON array), activate the most recently focused live window, and return the
event frame only to that window's WebView (EventBus subscribers still receive it once). System
delivery can precede the page registering its listener, so events enter a pending queue first; once
the frontend is ready it calls the command-layer wrapper `take_pending_documents()`, after which
only `file.opened` is consumed. Windows/Linux have no native runtime push (they return
`NotSupported`): document paths travel with the second launch's `startup_args` through
single-instance forwarding, and when an absolute path matches the openable extension list (merged
from `RuntimeConfig.openable_extensions` and the in-process `register_file_association` list) the
framework classifies it and **publishes `file.opened` targeted at one window**, using the same
pipeline and the same semantics as the macOS native path; when both lists are empty nothing is
recognised and the application still extracts paths itself from `instance.forwarded` or
`startup_args`. macOS applications must declare accepted extensions in `Info.plist` under
`CFBundleDocumentTypes`, otherwise Launch Services will not deliver them.

Ordinary window close interception: once `Window::set_close_request_handler(handler)` is armed, a
user-initiated native close (macOS close button / Cmd+W, Windows title-bar X / Alt+F4 / `WM_CLOSE`,
Linux/GTK title-bar X / Alt+F4 / WM delete protocol `delete-event`) is held and Runtime publishes
only `window.close_requested` for that window (payload `{"index":N}`, fired on the UI thread; the
EventBus still publishes exactly once). After the frontend confirms, it calls the built-in command
`window.close` (payload may be omitted or `{"index":N}`; when omitted the window is located from the
IPC caller context; the capability has the same name and needs `security().allow("window.close")`)
to let the close proceed; not calling it counts as cancel and the window stays open. Pages can use
the no-authorization-required `window.self_info` (`{}` → `{"index":N}`) to get their in-process
window slot; that index stays stable across window rebuilds but is not a persistent ID across
restarts. Inside a command handler `current_command_window_index()` reads the caller of this
invocation and works on the synchronous, Worker and UI execution paths; direct
`commands().invoke` calls from the backend can pass it explicitly as the third argument. When a
window becomes the key/foreground window, Runtime hands keyboard focus only to that window's own
WebView, and `focus_window()` does the same as a fallback; `focus()` is never called on other
windows. Without a handler the close behaviour is completely unchanged. Programmatic closes
(`Window::close()` / `close_window(index)`) always bypass interception. This capability covers
ordinary window close requests only, not system session end such as shutdown or logout (see "system
session end" below). Note macOS Cmd+Q goes through application termination, not window close
interception — to intercept application termination use `quit_guard` below (recommended) or the
compatibility mode `intercept_app_quit`.

Window slot lifecycle: when a window really closes (`window.close` after interception was released,
the red dot / X on a window without interception, or `Window::close()`), the platform layer calls
back exactly once through `Window::set_closed_handler` (UI thread). Runtime turns the slot into a
tombstone accordingly: it invalidates about references immediately, publishes `window.closed`
(`{"index":N}`, EventBus plus IPC delivery to live windows), and schedules the resource teardown
(metrics panel -> IPC bridge -> WebView -> window, same order as `restart_webview`) on the platform
main thread, so backend objects are not destroyed inside the window's own close callback stack. The
`windows_` vector is never erased and **a closed slot's index is never reused** (consistent with the
stable-index contract of `window.self_info`); `window_at` / `webview_at` return `nullptr` once
teardown completes, and `close_window` / `focus_window` / `restart_webview` / dirty scans / external
event target selection all skip closed slots. Applications can subscribe to `window.closed` to clean
up their own per-index state (for example mdpad's multi-window filtering). **Platform coverage, as
recorded:** all three platforms are wired to close notification (macOS `windowWillClose`, Windows
`WM_DESTROY`, Linux/GTK `destroy`). Verification tiers: macOS has slot-lifecycle regression tests
plus multiple real-machine acceptance rounds; Windows has the `WM_DESTROY` contract scenario
(`win32_close_guard` closed case, runnable without an interactive desktop) plus a full ctest 67/67
and a real-desktop e2e 11/11; Linux has the `destroy` contract scenario (`gtk_window_lifetime`,
xvfb) plus a full ctest 64/64 — a GTK real-desktop session round has not been added separately, so
neither platform may be described as macOS-grade "real-machine acceptance". `Runtime` destruction
raises a token first, so queued teardown blocks no longer touch the destroyed instance.

Application quit interception (framework default flow, recommended): with
`RuntimeConfig::quit_guard.enabled = true` the framework owns the whole flow — iterate current
windows, find and activate the first dirty window, and show the confirmation dialog. When
`quit_guard.save` is registered the dialog is three-way "save / don't save / cancel": save calls
`save(index)` synchronously for **all** dirty windows, and if any save fails the quit is aborted and
the process stays alive; don't save continues the quit; cancel aborts. Without `save` it explicitly
degrades to two-way "don't save / cancel" — there is no button that pretends a save succeeded. To
continue, the framework sets a force flag and re-enters the termination flow (the second pass is
released directly). The application supplies the dirty decision, an optional synchronous save and the
wording. There are two dirty sources, pick one: the `quit_guard.is_dirty(index)` callback (native
state, e.g. mote's `EditorController`), or per-window pushed flags via
`Runtime::set_window_dirty(index, dirty)` / the built-in command `window.set_dirty` (payload
`{"index":N,"dirty":true|false}`; omitting index uses the IPC caller window; the capability has the
same name and needs `security().allow("window.set_dirty")` — suited to frontend-derived state). The
callback takes precedence over pushed flags. The fields `title / message / save_label / confirm_label
/ cancel_label` can all be overridden (in the three-way form `confirm_label` is "don't save"), and
`include_window_name` controls whether the window title is spliced into the body.

**Platform coverage, as recorded:** the ordinary application-quit interception of `quit_guard` is
currently implemented on macOS only (`Platform::quit_guard_supported() == true`), covering Cmd+Q,
the menu quit item and Dock quit; all three end up in `applicationShouldTerminate:`. With `save`
registered these paths show the same "save / don't save / cancel" as window close; without it only
"don't save / cancel". Ordinary window close (including closing the last window) does not go through
`quit_guard`: the window-close flow belongs to the application, which can confirm via
`window.close_requested` or by taking over the native window close callback itself; termination
triggered by the last window closing is released by the framework with force and is not asked again.
So the confirmation shape for Cmd+Q / Dock quit versus "close the last window" may differ — that is
an intentional division of flow, not an inconsistent state. Windows/Linux have no equivalent system
level "quit the app" gesture, so ordinary `quit_guard` is not armed there (`initialize` logs
`quit_guard.unsupported`); window close (`WM_CLOSE` / GTK `delete-event`) is still covered by the
interception above. Session end initiated by the system (shutdown / logout / sign-out / SIGTERM) is
not an "application quit gesture" and is handled separately by `app.session_end` below; the session
handler is installed independently, so Windows can reuse the dirty check and confirmation dialog in
the Query phase even when `quit_guard_supported() == false`.

### System session end (`app.session_end`)

`Runtime::initialize()` connects `Platform::set_session_end_handler` to `Runtime::on_session_end`.
The platform calls it **synchronously** on the UI thread; Runtime first publishes `app.session_end`
synchronously through the `EventBus`, with payload:

--8<-- "_shared/snippets/api/session-end-payload.txt"

| Field | Notes |
| ---- | ---- |
| `phase` | `query` = an inquiry phase that can still be vetoed, currently Windows `WM_QUERYENDSESSION` only; `end` = final notification, no longer cancellable. |
| `reason` | `shutdown` / `logoff` / `sigterm` / `unknown`. |
| `source` | Actual source: `wm_queryendsession`, `wm_endsession`, `gtk_query_end`, `logind_prepare_for_shutdown`, `logind_session_removed`, `sigterm`. |
| `cancelable` | `true` only for a Windows Query that is not `ENDSESSION_CRITICAL`; `false` always for every Linux source and for the End phase. |
| `critical` | Windows `ENDSESSION_CRITICAL`; forced termination, not vetoable even when a window is dirty. |
| `proceeding` | The `wParam` of Windows `WM_ENDSESSION` (`FALSE` means this round of ending was cancelled); always `true` for non-Windows End. |

**What can be stopped:** only an ordinary, non-critical, cancellable Windows Query phase can veto
synchronously. When `quit_guard.enabled` and `RuntimeConfig::guard_session_end` (default `true`) are
both on, the event is `query` with `cancelable && !critical && proceeding`, and a dirty window
exists, the framework activates the first dirty window and calls `Platform::confirm_save_dialog`
(when `quit_guard.save` is registered) or `Platform::confirm_dialog` (when it is not), sharing the
dirty check and wording with ordinary quit. Cancel returns `false`, Win32 answers
`WM_QUERYENDSESSION` with `FALSE`, and this logout can be vetoed; choosing "save" makes the framework
save all dirty windows synchronously, and a failed save vetoes as well — success or "don't save"
returns `true`. The system continues with `WM_ENDSESSION`; the framework deliberately does **not**
exit inside Query, so the final wrap-up notification is not skipped. `ENDSESSION_CRITICAL` proceeds
even if the handler returns `false`. With `guard_session_end = false` only the event is published and
Windows Query passes by default; `EventBus` subscriber callbacks have no return value and cannot
replace the synchronous confirmation. The dialog prefers a runtime probe for `TaskDialogIndirect` and
falls back to `MessageBox`; the fallback only customises the title and body, while the buttons remain
system-localised "Yes / No / Cancel" (three-way) or "OK / Cancel" (two-way).

**What can only flush to disk and still be terminated:** the End phase and every Linux source offer a
single synchronous wrap-up window and cannot promise cancellation. When `quit_guard.save` is
registered, the framework automatically saves all dirty windows synchronously at `end` with
`proceeding=true` (no dialog); a failed save only logs `quit_guard.save_failed` and neither prevents
nor can prevent the system from ending. After Windows `WM_ENDSESSION(TRUE)` windows are in a closed
state, so a later `WM_CLOSE` destroys directly and no longer triggers `window.close_requested`;
`WM_ENDSESSION(FALSE)` (this round cancelled) leaves ordinary close behaviour untouched. After real
logout and restart acceptance runs — where `ENDSESSION(TRUE)` was confirmed — the test programs
received no further `WM_CLOSE` / `WM_DESTROY`, so saving must not rely on ordinary window close or
Runtime destruction. On Linux `gtk_query_end`, logind `PrepareForShutdown` / `SessionRemoved` are all
reported as `end` (`cancelable=false`), and SIGTERM calls `Runtime::quit()` after publishing the
event; the system or session manager may still terminate the process, so whether unsaved content
really lands depends solely on the work the application completes synchronously inside the event
callback. `Platform::session_end_query_supported()` returns `true` for Win32 only, which can drive UI
wording.

**Real-machine boundary (evidence and blind spots in the [2026-12-03 record](../verification/session-end-2026-12-03.md)):**
after an ordinary logout Query returned `FALSE`, the application survived and received
`ENDSESSION(FALSE)` about 60 seconds later; but in one real shutdown the ordinary Query had already
returned `FALSE` and about 5 seconds later an `ENDSESSION(TRUE)` carrying
`ENDSESSION_CRITICAL` arrived and the shutdown continued — so "Query returning FALSE definitely
blocks shutdown" cannot be promised. The Debian test machine does have an XFCE desktop (`xfce4-session`
is visible in the journal); `gtk_query_end` is currently documented only — no raw record with
`source=gtk_query_end` was found in command logs or the journal, so it must not be treated as
verified. A real systemd `poweroff` first received `logind_prepare_for_shutdown`, then SIGTERM, and
both saved synchronously inside the End callback; for a real restart only the
`logind_prepare_for_shutdown` save record was found, and the SIGTERM segment is truncated in the
existing excerpts. Neither of those two restart/shutdown rounds observed GTK `query-end` or a normal
`runtime_exit`. In a real `loginctl terminate-session`, an application still inside the session
cgroup received SIGTERM first, saved and exited, and never got `SessionRemoved`; only after moving
the test process out of the cgroup so it survived session removal did it receive
`logind_session_removed` for its own session and save. That notification does not mean the process
will definitely exit, nor is it a reliable wrap-up point reached on every logout. `SessionRemoved` is
parsed with logind's actual signature `(s session_id, o object_path)` and only accepts events matching
the cached path from `GetSessionByPID`. No logind delay inhibitor is implemented on Linux, so it
cannot be used to buy extra asynchronous save time.

**Synchronous boundary:** `app.session_end` is dispatched synchronously through the `EventBus` on the
platform UI thread, so native subscribers can do the real file writing there; the frontend
`window.__fns.onEvent` goes over asynchronous IPC and **cannot** be relied on as a guarantee of
"written before shutdown" or of a veto. Each Windows top-level window handles Query independently;
there is currently no cross-window merged confirmation. Whether the system keeps asking depends on
the previous window's result: measured with two dirty windows during a real logout, after the first
window cancelled only one confirmation appeared, the second received no Query, and about 60 seconds
later both windows received `ENDSESSION(FALSE)`; when synthetic Queries were sent separately and both
returned `TRUE`, each window showed one confirmation and each returned `TRUE`. The system shutdown UI
may still display "apps are preventing shutdown", and users or the system can force an end.
`SIGKILL`, power loss, crashes, forced session cleanup and timeout termination cannot be guaranteed to
deliver a notification or complete writing; the reliable fallback is native synchronous save, periodic
autosave, and crash/unsaved recovery.

Compatibility mode: `RuntimeConfig::intercept_app_quit = true` preserves the old behaviour — macOS
holds `applicationShouldTerminate:` and publishes only `app.quit_requested` (payload `{}`), and the
frontend confirms and calls the built-in command `app.quit` to release it; release goes through
`Runtime::quit()` (stops the main loop). When both are configured, `quit_guard` takes precedence.
Applications that wire nothing up keep the original direct Cmd+Q exit. The compatibility mode likewise
has a real interception effect on macOS only; on Windows/Linux, even when set to `true`, there is no
implemented application-level termination handler. System session end never uses the compatibility
mode; it is handled uniformly by `app.session_end`.

Accessibility: `apply_accessibility` returns the first non-`Ok` sub-status;
`AccessibleRole::Application` is unsupported by window backends. With
`forward_accessibility_preferences = true`, initialization reads system preferences and polls at about
1-second intervals, publishing `accessibility.changed` on change (camelCase JSON payload) while
injecting the preferences, name and role into `window.__fnsAccessibility` and `data-fns-*` attributes
on `documentElement`, re-injected automatically after navigation. Platform capabilities degrade
faithfully according to their actual mechanism: on Win32 `set_accessible_name` rewrites the window
title (MSAA/UIA derive the name from the title), `set_accessible_role` accepts only `Window`,
dialog/alert roles return `NotSupported`, and menu handles do not support separate accessible names
(`menu_accessible_names = false`, screen readers read the menu text); macOS expresses this via
`NSAccessibilityLabel` and `NSAccessibilitySubrole` (Dialog/SystemDialog); Linux sets roles through
ATK, and the `Application` role is unsupported. Applications should query `accessibility_support()`
before deciding the degradation path, and must not assume every sub-item succeeds.

`App` forwards `initialize / run / claim_instance / instance_state / enable_deep_link_events /
enable_file_open_events / take_pending_documents / commands / events / security / assets / about`,
plus `accessibility_support / accessibility_preferences / apply_accessibility / focus_webview /
refresh_accessibility`; for the remaining window, dialog, clipboard and similar capabilities use
`Runtime` directly.

## 4. Windows, WebView and platform

### Window (`fns/kernel/window.h`)

--8<-- "_shared/snippets/api/window-class.txt"

Size semantics: `WindowOptions::width/height` (the same shape for the main window
`RuntimeConfig::window` and framework-built-in windows, e.g. the default about window is 560x680,
`runtime_about.cpp:106-107`) are specified as **client-area size**, not frame size, and the unit
follows each platform's window-creation convention: on Win32 physical pixels, with the outer frame
derived from the client area at creation time using the then-current system DPI
(`AdjustWindowRectExForDpi(..., GetDpiForSystem())`, `win32_window.h:311`) — on high-DPI screens the
NC border thickens while the client-area reading stays constant (measured on H255: the about window's
`client_size()` remained `560x680` from 100% to 150% scaling, #18③); on macOS/GTK logical points
(`gtk_window_set_default_size` / contentRect). `client_size()` returns the same convention. When
verifying pixels with external tooling, an observer whose DPI awareness differs from the target
window yields virtualised readings divided by the scale factor; acceptance and troubleshooting
wording is in [troubleshooting.md](../troubleshooting.md) ("window readings and DPI awareness").

Last-window exit semantics (unified contract across the three backends, dogfood #21): closing any
framework top-level window (`close()` / the user clicking X) only removes that window from the
platform live set; **the main loop exits only when no other live framework top-level window remains
and `exit_on_last_window_closed` is YES (default)**. win32 decides this from the platform live-window
set inside `WM_DESTROY`, x11gtk from the empty-set condition of `windows_` in the destroy signal,
cocoa via a real window enumeration (excluding IME helper windows). Before the fix, win32/x11gtk meant
"closing any window exits" — applications with `exit_on_last_window_closed=false` (tray-resident) or
that must keep running after a secondary window (e.g. the about window) closes depend on this
contract. Explicit `quit()` / the `window.quit` command is unaffected by the live set and always
exits; bare windows not assembled through platform `create_window` keep the old behaviour. WebView2
host `SoWB_*` windows and IME phantom windows do not enter the live set. Troubleshooting: see
[troubleshooting.md](../troubleshooting.md) ("main window freezes after closing a secondary window").

### WebView (`fns/kernel/webview.h`)

| Method | Notes |
| ---- | ---- |
| `load_url` / `load_html` | Navigation; WebView2/WKWebView cache the last request before ready |
| `eval` | Runs a script without returning the result |
| `eval_with_result(script, cb)` | Evaluates an expression and asynchronously returns `EvalResult`; `value` is JSON text, and Promises are awaited where supported |
| `export_pdf(path, cb = {})` | Exports a PDF directly to the given path without a print dialog |
| `print` | Defaults to running `window.print()` |
| `resize` | Keeps in sync with the host window's client area |
| `on_navigation_completed(cb(bool))` / `on_message(cb(string_view))` | A later registration overrides an earlier one; a host registering `on_message` displaces that window's kernel IPC bridge (see "message channel discrimination and ownership" below) |
| `on_crashed(cb())` | Abnormal renderer exit; backends without support ignore it silently |
| `set_file_drop_handler(cb(paths))` | Returns real absolute paths when files are dropped; on Windows also posts a `file_drop` JSON to the page; unsupported platforms return `NotSupported` |
| `perform_standard_edit(command)` | Runs undo/cut/copy/paste/select-all etc. through the native editing channel |
| `post_text` | Sends plain text downstream (Base64 of the IPC frame) |
| `set_asset_provider` | Binds the `app://` interception; the provider must outlive the WebView |
| `set_file_drop_enabled` | Whether files may be dropped, returns `false` when unsupported |
| `set_accessible_name` | Accessible name for the web content, returns `NotSupported` when unsupported |
| `focus_webview` | Moves keyboard focus into the web content (Tab enters the page) |
| `set_tab_cycle` | Tab cycles between the first and last element inside the page; when off, native cycling applies |

Callback types: `NavigationCallback`, `MessageCallback`, `CrashCallback`, `EvalCallback`,
`PdfExportCallback`, `FileDropCallback`.

#### Message channel discrimination and ownership (host responsibility, #14)

`on_message` is a **shared raw text channel**: the kernel does not discriminate senders, does not
supply a source or frame URL, and does not guarantee that only page messages arrive. Known writers on
this one channel:

| Writer | Shape | Ownership |
| ------ | ---- | ---- |
| Official frontend client `fns/frontend/ipc_client.h` | Base64-encoded IPC frames (magic `FNS1`, `include/fns/ipc/frame.h:8`) | Consumed by the kernel; non-frame text goes to `reject()` (`src/kernel/ipc_bridge.cpp:268-272`, returns `bad_request` plus a warn) |
| `eval_with_result` delivery (**Windows only**) | `fnsEval:<id>:ok:` / `:err:`, posted by the script itself via postMessage (`src/platform/windows/win32_webview_eval.cpp:36-40`) | Swallowed by the platform layer first (`win32_webview_eval.cpp:45-52`, `win32_webview.cpp:229-236`), not delivered to the host. macOS/Linux use native asynchronous callbacks and do not occupy the channel (`src/platform/macos/cocoa_webview_eval.mm:29`, `src/platform/linux/x11_webview_eval.cpp:9`) |
| CSP violation reports | `fnsCsp:<json>` (`src/platform/webview_csp.h:34-38`) | On Windows this **shares** the channel with page messages and the platform layer normalises it into diagnostic events first; macOS uses a separate `fnsDiag` handler (registered at `src/platform/macos/cocoa_webview.mm:36`, consumed at `:61-63`) and does not mix streams |
| Unprefixed page `postMessage` | Arbitrary text | **Everything is delivered to the host callback** — the page itself, third-party scripts inside the page, and probe scripts injected by the host are indistinguishable |

Drag and drop is not a writer on this channel: native drops go through the `set_file_drop_handler`
callback and additionally `PostWebMessageAsJson` to the page
(`src/platform/windows/win32_webview_drop.cpp:173-179`); only if the page echoes it back does it
appear in the last row's shape.

**Single-subscriber hard constraint** (more important than namespacing): each `WebView::on_message`
instance has exactly one callback slot (`include/fns/kernel/webview.h:106`; all four backends do
`message_cb_ = std::move(callback)` — `src/platform/windows/win32_webview.cpp:116`,
`src/platform/macos/cocoa_webview.mm:115`, `src/platform/linux/x11_webview.cpp:72`,
`src/platform/null/null_platform.cpp:43`), so a later registration overrides an earlier one. And
`Runtime` unconditionally creates the kernel IPC bridge for every window, and the bridge occupies this
slot in its constructor (`src/kernel/runtime.cpp:326-333`, `src/kernel/ipc_bridge.cpp:50-52`).
Therefore a host registering its own `on_message` **silently displaces that window's kernel IPC**: no
error, no warning — `ipc_client` calls simply never answer (mote and the xiaotu site shell both made
the deliberate choice of "raw channel only, no kernel IPC"). Conversely, if page messages reach the
kernel bridge first they only hit `reject()` and the host never sees them. Getting both today means
splitting by prefix inside the host callback and re-feeding manually; the framework provides no
primitive for it.

So **the host must supply its own namespace and generation (sequence) guards**, otherwise any sender,
any page, and any late message can advance the host state machine. Two measured shapes, chosen
according to the host's session semantics: **generation guard** (long-session applications)
`<app-ns>:<generation>:<payload>`, dropping any mismatch — see mote's `Shell::onRawMessage` (`mote`
repo `shell/fenestra_win/mote_fenestra_win_window.inc:156-179`, registered at `:17` in the same file,
sender side `mote_fenestra_win_page.cpp:35`); **phase sequence guard** (one-shot verification/self-test
flows) `<app-ns>:<seq>:<payload>`, advancing only when the sequence exactly equals the host's
expectation, with the rejected count written into the report — see the xiaotu site shell (`site` repo,
`fenestra-desktop` branch, `desktop/src/main.cpp` `probe_message()` and the
"message channel discrimination contract" section of `desktop/README.md`, including the golden path
plus two measured mutations).

Two disciplines: first, sequence parsing must bound the **digit count** as well (treat all in-page
input as an attack surface), otherwise over-long numeric strings overflow in the integer parse — mote
is saved by `std::stoull` throwing `out_of_range` (`mote_fenestra_win_window.inc:166-173`), the site
shell by an explicit 9-digit cap. Second, page-side sending branches by platform: Windows uses
`chrome.webview.postMessage`, macOS/Linux use `webkit.messageHandlers.fns.postMessage` (handler
registration at `src/platform/macos/cocoa_webview.mm:31`, `src/platform/linux/x11_webview.cpp:17`); a
host that only writes `chrome.webview` receives not a single receipt on macOS/Linux, and the symptom
is "the page did nothing" rather than an error (measured case).

**Why this was not folded into the framework** (the #14 assessment conclusion): namespace and
generation semantics belong to the application (some hosts genuinely want arbitrary page-defined
messages), and the kernel cannot answer "which messages are legitimate" on the host's behalf; the real
gap is **single subscription per channel**, not a missing prefix filter — adding an
`on_message(namespace)` overload would only turn "two registrants shadow each other" into a harder
new trap. This round therefore closes the contract and the reference implementations only; a design
entry will be opened separately under "design before implementation", topic = multi-subscription /
reuse primitives (registration returns an unregisterable handle, kernel-reserved prefixes
`fnsEval:` / `fnsCsp:` / IPC frames excluded from reuse, and coexistence order with
`KernelIpcBridge`).

### Platform (`fns/kernel/platform.h`)

--8<-- "_shared/snippets/api/platform-class.txt"

Factories: `make_win32_platform()`, `make_cocoa_platform()`, `make_x11_platform()`,
`make_null_platform()`. `make_null_platform()` is side-effect free for tests and headless
environments, and its `post` executes in place.

`configure_webview_user_data` is called by `Runtime::initialize` before windows and WebViews are
created: `app_id` comes from `[app].identifier`, falling back to `[crash].app_id`, and the backend
falls back to `fenestra`. The default directory is
`%LOCALAPPDATA%\<sanitized app_id>\WebView2` (app_id keeps only ASCII letters, digits and `. _ -`,
collapsing everything else to `_`, and avoiding Windows reserved device names); an empty
`override_dir` uses the default, relative paths resolve against `%LOCALAPPDATA%`, absolute paths are
used as-is. Only the WebView2 backend honours this; other platforms ignore it. The same Windows user
cannot share one directory across integrity levels — WebView2 fails to initialise with
`E_ACCESSDENIED`, and the `webview.environment_failed` `detail` reports the integrity level and the
UDF ACL incompatibility.

### Desktop integration capability matrix

| Capability | Windows (Win32 + WebView2) | macOS (Cocoa + WKWebView) | Linux (GTK + WebKitGTK) | null backend |
| ---- | ---- | ---- | ---- | ---- |
| `eval_with_result` | Supported; synchronous values and Promises both return via the message channel | Supported; `callAsyncJavaScript` awaits Promises (macOS 11+, older systems degrade to synchronous evaluation) | Supported; WebKitGTK 2.40+ awaits Promises, earlier versions degrade to synchronous evaluation | `false` |
| HTML clipboard | Supported; `CF_UNICODETEXT` + `HTML Format` (CF_HTML) | Supported; `NSPasteboardTypeHTML` + `NSPasteboardTypeString` | Supported; `text/html` + `UTF8_STRING` | `false` / `nullopt` |
| Image clipboard | Supported; registered `PNG` format (reads PNG only, no CF_DIB conversion) | Supported; `NSPasteboardTypePNG`, TIFF may be converted to PNG on read | Supported; `image/png`, other image formats may be converted to PNG on read | `false` / `nullopt` |
| Drop path callback | Supported (on demand): after `set_file_drop_handler`, WebView2 external drop is disabled and the implementation registers its own `IDropTarget` accepting only `CF_HDROP` on the render child window (falling back to the parent window on failure) | Supported; a WKWebView subclass reads file URLs from the drop pasteboard | Supported; reads `text/uri-list`, in-page drop behaviour unchanged | `NotSupported` |
| PDF to disk | Supported; `ICoreWebView2_7::PrintToPdf` | Supported; `createPDFWithConfiguration` (macOS 11+) | Supported; `WebKitPrintOperation` sets the export file name | `false` |
| Standard edit menu | Supported; mapped to `document.execCommand` inside the WebView | Supported; menu items go straight through the responder chain (`cut:` / `copy:` / `paste:` / `selectAll:`) | Supported; `webkit_web_view_execute_editing_command` | Not applicable |

`NotSupported` is an explicit platform boundary, not a placeholder for "not yet implemented"; callers
should choose their degradation path accordingly.

#### Windows drag-and-drop takeover details

> For user-facing integration and cautions see [Getting Started · Windows file drag and drop](getting-started.md);
> for the full symptom set, log signatures, root cause and fix see
> [troubleshooting.md](../troubleshooting.md) ("Windows file drop does nothing").

- Enabled only by calling `WebView::set_file_drop_handler` (or `Runtime::set_file_drop_handler`);
  without that call WebView2's native drag-and-drop behaviour is unchanged.
- Must be called once the WebView2 controller exists (for example in a navigation-completed callback);
  calling earlier returns `Failed`.
- On enabling, `ICoreWebView2Controller4::AllowExternalDrop` is set to `FALSE` first, then an
  `IDropTarget` accepting only `CF_HDROP` is registered.
- Registration prefers the window nearest the pointer: `Chrome_RenderWidgetHostHWND` →
  `Chrome_WidgetWin_1` → `Chrome_WidgetWin_0` → the controller's parent window, stopping at the first
  success.
  - `AllowExternalDrop(FALSE)` only stops Chromium from creating new drop targets; it cannot stop the
    one it already registered on the render child window. Registering only on the parent window means
    the moment the pointer enters the body the child window's target takes over and returns
    `DROPEFFECT_NONE` (symptoms: red prohibition cursor, `DragLeave` immediately after `DragEnter`,
    `Drop` never arriving).
  - Therefore when a child-window registration returns `DRAGDROP_E_ALREADYREGISTERED`, `RevokeDragDrop`
    is called first and registration retried; cross-process windows (such as `Chrome_WidgetWin_1`) that
    fail registration fall through to the next layer, ultimately the parent window.
  - Revoke happens in `set_file_drop_handler({})`, in destructors and on the WebView destroy path, and it
    revokes exactly the window where registration actually succeeded, leaving no dangling target.
- The drop point yields real paths via `DragQueryFile`; the page receives a `PostWebMessageAsJson`
  message:
--8<-- "_shared/snippets/api/file-drop-message.txt"
  The C++ `FileDropCallback` still fires with the same path list.
- Cost: once enabled, in-page native drag-and-drop is unavailable, including dragging in text/images
  and HTML5 `dragover` highlighting; that is the necessary consequence of taking over OLE drag and drop.
  After enabling, do not call `set_file_drop_enabled(true)` again, or WebView2 will seize drop back.
- Passing an empty callback revokes the `IDropTarget` and restores `AllowExternalDrop`.

## 5. Commands and IPC

### CommandRegistry (`fns/kernel/command.h`)

--8<-- "_shared/snippets/api/command-registry.txt"

The registry is thread safe; the pointer returned by `find` stays valid while the table is unchanged,
and `invoke` converts handler exceptions uniformly into `Status::Failed` carrying an exception summary
in `detail`. During `invoke`, a `CommandContext` is installed for the handler (below); `runtime` comes
from the `set_runtime` mount point (null pointer when unmounted), `window_index` follows
`source_window` or thread-local inheritance, and `cancel` defaults to "not cancellable".

### Asynchronous execution (`fns/kernel/command_executor.h`)

Asynchronous by default: `CommandDescriptor::exec_on` defaults to `ExecOn::Worker`, and commands run
on the `CommandExecutor`'s fixed-size pool (`RuntimeConfig::ipc_workers`, 0 meaning 2..8 derived from
hardware concurrency); results are switched back to the UI thread through the platform message loop,
so the UI is never blocked.

- Synchronous fast path: `sync_ok` applies only to `ExecOn::Worker` commands; when true the bridge
  skips the pool and calls the handler directly on the IPC/UI thread, suitable for memory-level reads
  like `get_window_size`, and the handler must not block. Commands that must touch the UI should still
  be marked `exec_on = ExecOn::Main` explicitly.
- Same-name serialization: with `CommandDescriptor::serial = true`, **the same command name** never
  executes concurrently, which serialises operations on one entry point; different names hold separate
  permits and never block each other. When several commands read and write the same resource, use an
  application-level lock inside the handlers or merge them into one serial command. `FNS_COMMAND_ARGS(...)`
  supports the attributes `thread` / `capability` / `timeout_ms` / `sync_ok` / `interactive`; **any other
  key (including `serial`) errors at generation time** instead of being silently ignored — when you need
  serial, set the descriptor after registration.
- State machine: `Pending -> Running -> Responded / Failed / Cancelled / TimedOut`; both `Pending` and
  `Running` can move to `Cancelled` / `TimedOut`, and any result arriving afterwards is discarded.
- Timeout: when `timeout_ms` elapses the reply is `Error("timed_out")`; `timeout_ms <= 0` means no
  timeout. **The limit is a lower bound, not a hard upper bound**: timeout evaluation happens on a
  single polling timer thread, so a report never arrives earlier than `timeout_ms`; but if that thread
  was starved past the handler's completion point (observable on few-core shared runners) and the task
  was already terminated by a success result, the reply is a `Response`, not `timed_out` — termination
  points do not re-check the deadline. So `timeout_ms` never promises "this will end as `timed_out`";
  use cases that need a deterministic order should keep the handler past the timeout point (sleep a
  multiple of the limit, or block until assertions finish) rather than putting the limit and the handler
  duration at the same millisecond scale (#25 case). `CommandDescriptor::interactive = true` (generated
  attribute `interactive = true`) marks an interactive command: waiting for the user is normal duration,
  so the timeout deadline is waived at submission and a late success result still goes through the
  unified state machine. Queued same-name serial tasks remain subject to the timeout — a long head task
  holding the serial permit does not exempt later tasks; timeouts/cancellation remove tasks from the wait
  queue and release the serial permit.
- Cancellation: when the frontend aborts, a `Cancel` frame (type 5) is sent, the kernel marks
  `Cancelled` and replies `Error("cancelled")`; both queued and running tasks can be cancelled, and
  cancellation does not preempt a started worker thread — it only discards its result. Cancellation and
  timeout both set the cooperative `stop_token` (handlers observe it via `CommandContext::cancel` and may
  exit long waits early); the executor also sets cancel tokens on unfinished tasks before `stop()`.
- Context injection: during handler execution `fns::kernel::current_command_context()` reads
  `CommandContext{runtime, window_index, cancel}`, valid on the synchronous (`sync_ok`), Main and Worker
  paths, installed by `CommandContextScope` and restored in pairs. Runtime no longer needs an
  application-side global pointer (dogfood #9); `cmdgen` supports declaring
  `fns::kernel::CommandContext` as the **first parameter** of a command (auto-injected, absent from the
  payload and the TS bindings; declaring it elsewhere errors at generation time). Caller-window reads
  remain available via `current_command_window_index()` / `CommandWindowScope`.
- Error propagation: every Error frame payload is the unified `{"code":"..."}` envelope, upgraded to
  `{"code":"...","detail":"..."}` when a handler supplies detail (`Status` maps completely to
  `invalid_argument` / `not_found` / `forbidden` / `not_supported` / `wrong_thread` / `conflict` /
  `failed`); the registry `invoke`, the IPC bridge Worker task and the executor catch points all write
  `std::exception::what()` or "non-standard exception" into detail, with exceptions normalised to
  `failed`; invalid Base64 or an invalid frame returns a `bad_request` envelope. Handlers can carry
  detail through `fns::kernel::CommandError`.

  **Envelope decision (2026-12-03, based on `788561b` and the current code)**: kernel
  synchronous/asynchronous paths, generated adapters and the plugin-host boundary no longer each use a
  bare code, a `Forbidden`-specific structure, or discard the error message; `make_error_envelope` is the
  single construction point for Error frame envelopes, `detail` appears only when non-empty and is
  escaped uniformly. `code` is the stable machine-readable state; `detail` is optional diagnostic text
  with no promise that it is programmatically branchable — do not add `hint` to the command error schema.
  `hint` belongs only to `diagnostic::Event`'s `{url, reason, hint?}` fields, used by navigation/CSP/asset
  diagnostic events. Response frames still carry success results only; within the compatibility window the
  frontend may parse old bare codes, but new code must send envelopes. This decision concerns IPC error
  frames and is not the same protocol as the update manifest's `manifest.sig` signature envelope.
- Diagnostics: `CommandExecutor::pending_count()` returns the number of tasks not yet reclaimed in the
  request table; it should return to 0 once everything reaches a terminal state, useful for tracking
  record leaks after timeout/cancel.
- `Main` commands always execute on the platform UI thread (#18②): when the caller is already on the UI
  thread, no platform is mounted on the registry, or the platform has not entered `run()` yet, the handler
  is inlined (avoiding post-and-wait self-deadlock); **a synchronous Main command call from a non-UI thread
  is re-posted through `Platform::post` and blocks until the UI loop pumps the task** — if the UI loop is
  blocked by an application handler, the caller waits with it, consistent with the existing queueing
  semantics of the IPC bridge Worker/executor. As a result,
  `commands().invoke("about.open"/"window.open"/…)` from a Worker thread no longer creates windows on the
  calling thread. When `invoke` re-posts, the source window is pinned to the task
  (`CommandWindowScope`), so UI-thread local values are unaffected by leftovers on the calling thread.
  Cancel cannot be received while a Main command runs; use the default Worker scheduling for blocking work.

### IpcBridge (`fns/kernel/ipc.h`)

--8<-- "_shared/snippets/api/ipc-bridge.txt"

`runtime` is the host pointer (`Runtime` passes `this` when creating the bridge): while a Worker command
handler runs, `CommandContextScope` installs the context and the handler uses it to reach Runtime;
standalone bridges and tests may leave it null, in which case the context's `runtime` is empty. The
`interactive` descriptor of Worker commands waives the timeout on this path.

The bridge decodes frontend messages and dispatches them to the command registry, capability checks are
performed by `CapabilityPolicy`, and events are delivered to both the `EventBus` and the page. When
`executor` is null every command runs synchronously on the calling thread, and when `post_to_ui` is null
results call back on the calling thread — omitting both is recommended only in tests or single-threaded
platforms.

### Built-in filesystem command set (`fns/kernel/fs_commands.h`)

--8<-- "_shared/snippets/api/fs-options.txt"

- Commands and wire format: `fs.read {"path"}` → `{path,size,mtime,content}` (`mtime` in Unix
  milliseconds, same source as `fs.stat`, serving as the write-guard baseline);
  `fs.write {"path","content"[,guard fields]}` → `{path,size}`;
  `fs.write_atomic {"path","content"[,guard fields]}` → `{path,size}`;
  `fs.stat {"path"}` → `{path,exists,type,size,mtime}` (`type` is `file` / `dir` / `other` / `none`,
  `mtime` in Unix milliseconds); `fs.list {"path"}` →
  `{path,truncated,entries:[{name,type,size}]}`. The frontend calls these through
  `window.__fns.invoke(...)` or generated bindings.
- Capability wiring: the capability has the same name as the command (`fs.read` / `fs.write` /
  `fs.write_atomic` / `fs.stat` / `fs.list`), `CapabilityPolicy` denies by default, and grants must be
  explicit via `[permissions] allow` (wired through `apply_permission_options`) or `security().allow()`.
  Verb granularity never overlaps: granting `fs.read` does not allow `fs.write`, and `fs.list` needs a
  separate grant.
- Minimum granularity: `fs.stat` answers existence, type, size and mtime for a single path; any payload
  field other than `path` (e.g. `list` / `entries` / `recursive`) returns `invalid_argument`, so it
  carries no directory-enumeration power; enumeration still needs a separate `fs.list` grant.
- Atomic write: `fs.write_atomic` first writes a temp file in the same directory and flushes it
  (`fsync` / `FlushFileBuffers`), then replaces the target with `rename` / `MoveFileEx`; any failing
  step cleans up the temp file and leaves the target's original bytes untouched, so no truncated
  half-written file remains.
- Write-side guards (fenestra#19, design in `docs/fs-write-guard.md`): `fs.write` / `fs.write_atomic`
  accept three optional payload fields — `if_exists` (`"overwrite"` default / `"fail"`; `fail` rejects an
  existing path), `expect_mtime` (integer Unix millisecond baseline) and `expect_size` (byte integer
  baseline). Presenting any one activates the guard; presenting several is AND-evaluated. Validation
  happens inside the framework before any filesystem change (including creating parent directories),
  eliminating the two-step application-side `fs.stat` → `fs.write` TOCTOU. Unsatisfied → `conflict`
  (detail includes the expected value, the observation and the fix; nothing written); an invalid guard
  field value → `invalid_argument`; unreadable file state or timestamp → `failed` (nothing written).
  **Without guard fields the behaviour is byte-for-byte the same as earlier versions (unconditional
  overwrite, the legacy default).** Guards are optimistic concurrency checks, not locks: a
  millisecond-scale window remains between check and write, and `mtime` precision is limited by the
  filesystem timestamp granularity (FAT-family is second-level), so consumer-facing wording should say
  "may have been modified externally".
- Path boundary: relative paths resolve against the first root; after canonicalisation (including symlink
  expansion) the result must fall inside some root, otherwise `forbidden` (detail pointing at
  `FsOptions::roots` and the temporary grant table); fail-closed when `roots` is empty and no
  `temporary_scope` is attached; when `roots` is empty but `temporary_scope` is attached, absolute paths
  hitting the temporary table are still allowed (relative paths with no resolution base are always
  rejected).

### Per-file temporary grants from file dialogs (`fns/kernel/fs_scope.h`)

--8<-- "_shared/snippets/api/fs-temporary-scope.txt"

- Semantics: when a file dialog returns **confirmed**, `Runtime::request_file_dialog`
  (`show_file_dialog` delegates to it on the same path) registers every entry of `result.paths` into the
  Runtime-held `FsTemporaryScope` **before** forwarding the result to the application callback; cancel
  (`confirmed=false`) registers nothing. Once the application wires the same table into
  `FsOptions::temporary_scope`, the files the user picked are immediately readable/writable through
  `fs.*` commands with no static capability grant and no dynamic capability grant.
- Exact paths: both registration and matching use canonical exact paths (Windows additionally lowercases
  ASCII). Selecting a directory grants only that directory itself (`fs.list` is possible), with no
  cascade to child or sibling entries; selecting one file does not cover other files in the same
  directory.
- Lifetime: valid for this process only, never persisted, never across restarts; after a restart the same
  file is refused again by `fs.read`. Capacity cap `kMaxPaths`, overflow evicting the oldest registration
  FIFO-style.
- Boundary: external-event paths such as `Runtime::take_pending_documents` / `file.opened` do **not**
  auto-register — those are launch arguments and deep links, not a user authorization from this dialog.
  Frontend `fs.watch`-style push is out of scope here (the framework has no file-watching capability yet;
  it needs to be designed together with a runtime push channel).
- Limits: exceeding the read/write byte cap returns `invalid_argument` (detail pointing at
  `max_read_bytes` / `max_write_bytes`); `fs.list` is non-recursive and truncates beyond
  `max_list_entries` with `truncated: true`.
- Scheduling: all five commands are `Worker` + `serial = true`, but the serial permit is isolated per
  command name, so this only avoids concurrent execution of **the same command**; it does not serialise
  `fs.read`, `fs.write`, `fs.write_atomic`, `fs.stat` and `fs.list` against each other, and it is not a
  cross-command file transaction or lock. Write guards are not locks either — they collapse "check +
  write" into one handler to remove the two-step window, but an external program changing the file after
  the guard passes and before the write can still be missed (`expect_mtime` granularity follows the
  previous item).
- Path encoding: UTF-8 is the convention at the command boundary; on Windows the implementation converts
  explicitly between native wide characters and UTF-8 with `MultiByteToWideChar` /
  `WideCharToMultiByte`, and never treats `path::string()`'s ACP narrow string as UTF-8. For symptoms,
  root cause and fix see [Getting Started · Windows non-ASCII paths](getting-started.md) and
  [troubleshooting.md](../troubleshooting.md) ("Windows non-ASCII paths").

### Built-in shell command set (`fns/kernel/shell_commands.h`, built-in commands `shell.execute` / `shell.spawn` / `shell.kill`)

- Single configuration source (fenestra#9, design in `docs/shell-http-commands.md`): the allow-list's
  **only effective source** is the `[shell]` section of Fenestra.toml. `Runtime` registers the command
  plane only when `[[shell.allowed]]` declarations exist — **no configuration = the command does not
  exist = the gateway answers `not_found` (unregistered semantics), not `forbidden` from a registered
  command checked per call**. An application calling `register_shell_commands(CommandRegistry&,
  ShellOptions)` directly is only a library-level escape hatch (self-built hosts / no config file);
  through `Runtime` assembly the configuration wins and is **never merged with code-side options**, to
  prevent silent privilege expansion — do not assume a declaration in code makes it usable.
- Allow-list entry `[[shell.allowed]] = { name, path, args, resolve }`: `name` is the payload's
  `program` call key; `path` is an absolute path, a `$APPDIR` prefix (expanded at registration time to
  the application directory, for sidecars bundled by `[package] resources`) or a bare command name (which
  requires explicit `resolve = "path"` to permit PATH lookup; the default `fixed` locates exactly by
  `path` and refuses PATH escape); `args` is the argument template: literal segments must match
  character for character, `{n}` placeholder segments (`n` a non-negative integer) accept exactly one argv
  token. **No platform ever concatenates a shell command line** — Windows uses `CreateProcessW` with MSVCRT
  wide-char quoting/escaping, POSIX uses fork plus an exec argv array; space/Chinese/quote/backslash
  injection samples are permanent test cases.
- Commands and wire format: `shell.execute {"program","args"[,"timeout_ms"]}` →
  `{program,exit_code,stdout,stderr,stdout_truncated,stderr_truncated,timed_out}` (stdout/stderr truncated
  independently at `shell.max_output_bytes`, default 256 KiB); `shell.spawn {"program","args"}` →
  `{program,pid}` (detached background process, output discarded to `NUL`/`/dev/null` — **for background
  resident processes only**; use `shell.execute` when you need to see output, a `shell.output` event is a
  later item); `shell.kill {"pid"}` → `{pid,state}` where `state` is `killed` (SIGTERM → bounded wait →
  SIGKILL escalation) / `already-exited` (already reaped, exit code unavailable) / `not-managed` (not in
  this process's spawn registry). Only pids spawned and registered by this process can be killed
  (in-process registry, invalidated on restart), preventing pid-collision kills of user processes.
- Timeout = active kill: the handler holds its own deadline (default `shell.timeout_ms` 30 s, overridable
  by payload) and terminates the child process before returning `timed_out: true` — not the command
  executor's "discard the late result without killing the process" contract; when `shell.execute` returns
  the **direct child is already killed and reaped** (Windows `TerminateProcess` plus bounded wait; POSIX
  SIGTERM → bounded wait → SIGKILL per process, children in their own `setsid` session). Descendants below
  the direct child (e.g. processes spawned again by `cmd /c`) are outside the kill scope, same on the spawn
  side.
- Capability wiring: the capability has the same name as the command, `CapabilityPolicy` denies by
  default, and grants must be explicit via `[permissions] allow`. Payload guards follow the fs discipline:
  invalid JSON / unknown fields / wrong types = `invalid_argument`; programs outside the allow-list /
  argument templates that do not match = `forbidden`, each with a three-part detail naming
  `Fenestra.toml [[shell.allowed]] name=...`.
- Scheduling: all three commands are `Worker` + `serial = false` (no shared inter-process state, unlike
  the fs set's `serial = true`).

### Built-in HTTP command set (`fns/kernel/http_commands.h`, built-in command `http.fetch`)

- The single-configuration-source discipline is identical to shell: `[http] allowed_hosts` is the **only
  effective source**; no configuration = `http.fetch` does not exist = gateway unregistered semantics;
  `register_http_commands(...)` is only a library-level escape hatch and is never merged with
  configuration. Each `allowed_hosts` entry is validated by `normalize_connect_origin` into an exact
  `scheme://host[:port]` origin (http/https, no path/query/credentials).
- Commands and wire format: `http.fetch {"url"[,"method","headers","body","timeout_ms"]}` →
  `{status,headers,body,truncated}`. `headers` must be a JSON object with string values; in the response,
  repeated header names (e.g. `set-cookie`) are merged into arrays and the rest are strings (cookies are
  passed through unpruned — proxy semantics are not the framework's to adjudicate); `body` is truncated at
  `[http] max_response_bytes` (default 2 MiB) with `truncated: true`; a response body that is not valid
  UTF-8 = `failed` (`response body is not valid UTF-8`, an honest MVP boundary). The default User-Agent is
  `fenestra-http/1.0`, overridable through payload headers.
- Per-hop redirect validation: platform automatic following is disabled in all three transport backends
  (WinHTTP/curl/NSURLSession); the redirect loop is driven by the command layer — each hop's `Location` is
  resolved to an absolute URL against the base and re-checked against the origin allow-list, ≤ 5 hops; a
  host that is not declared or too many hops = `forbidden` with three-part detail, and no request is sent to
  that peer.
- Relation to CSP (must be kept apart): `[http] allowed_hosts` governs **framework-proxied egress**, while
  `[security].allowed_connect_origins` governs **direct in-page connections from the webview**; they are two
  independent gates, neither implying the other — allowing fetch does not open the CSP, and vice versa.
- Scheduling: `Worker` + `serial = false` (http concurrency is the norm); timeout semantics match shell —
  the handler holds its own deadline (payload `timeout_ms` valid domain 1..600000, clamped), and on elapse
  the connection is dropped with `failed` (detail naming `timeout_ms` and how to adjust it) rather than
  waiting for the executor to discard the result.

### About page (`fns/kernel/about.h`)

--8<-- "_shared/snippets/api/about-options.txt"

- Data API: `Runtime::about().info()` / `info_json()`; the corresponding built-in command is `about.info`
  (same-named capability, denied by default), and applications may render it themselves. `info_json`
  includes `extraFields` / `links` / `actions` as well (actions carry only id/label/command, no callbacks).
- Default page: `make_default_about_page()` produces complete HTML that always shows the application
  version, build number, framework version, current version, update status, last check and diagnostics
  path; then `extra_fields` (string key/value, optionally with a link) in injection order, then the link
  area and the action area. The page is served through the built-in route
  `app://localhost/__fenestra/about.html`, with `__fenestra/about.css` / `about.js` / `ipc.js` also
  served. An empty branding block is omitted entirely.
- Extra-field boundary: `AboutExtraField` carries string values only, at most one link; there is no
  arbitrary widget/component support, so the default page does not grow into a small UI framework.
- Link area: `AboutLink` is rendered by the framework as `<a>`, with semantics left to the platform
  navigation policy (external links go to the system browser); the framework assigns no meaning such as
  "official site".
- Action area: `AboutAction` is expressed with a stable `id`; `handler` runs on the UI thread, `command`
  goes through the command registry. The framework does not interpret semantics such as "check for
  updates". Default-page action buttons forward the id through `about.action` (same-named capability,
  allowed at framework initialization).
- Refresh boundary: after an application action obtains new state, write it back with
  `Runtime::about().set_update_status(status)` (or reinstall the provider), then call
  `Runtime::refresh_about_window()` to re-render the default page; the framework does not run the check on
  the application's behalf. The default page also exposes `window.__fnsAbout.refresh()` for applications that
  take over refreshing entirely. Diagnostic text is generated at render time, so copying after a refresh
  yields the latest state.
- Pluggable: `AboutOptions::page` or `Runtime::about().set_page(...)` can replace the default page entirely
  (only for cases that genuinely need a different layout); clearing it restores the default implementation.
- Opening the page: `Runtime::show_about_window()` or the built-in command `about.open` (Main thread,
  same-named capability). The window does not go through `window.close_requested` interception. When an about
  window is already open, `show_about_window()` focuses and reuses it directly without creating a new slot;
  after it closes (through the `window.closed` pipeline) the reference is invalidated automatically and the
  next call opens a new window. Thread safety of the reuse decision and window creation: concurrent calls
  through the command path (`about.open`) are serialised onto the UI thread by the registry's Main-command
  marshaling, so multiple threads no longer produce two about windows (#18②, contract in
  `tests/main_thread_dispatch_test.cpp`); calling `show_about_window()` directly remains a UI-affine API —
  from non-UI threads use `commands().invoke("about.open", …)`. The Windows real-machine reuse tier is in
  `docs/capability-matrix.md` §3.8 (see also the [English copy](capability-matrix.md)).
- Update status: `update_status` is bridged by the application from its updater's last check result; the
  framework only displays it and changes no channel, forced or signature semantics.
- Diagnostics copy: `about_diagnostics_text` includes framework fields, `extra_fields`, links and action
  identifiers (id/command), reads data only and performs no action, so the copied result is self-contained.
- Branding and diagnostics paths belong to application configuration: when `app_version` / `build_number` /
  `diagnostics_path` are empty the page honestly shows "not provided" / "not configured".

### Global hotkeys (`fns/kernel/hotkey.h`, built-in commands `hotkey.*`)

Application-level global hotkey registration (#8 WP1): combo text parsing, the Runtime registry, hit
dispatch and the three native backend implementations.

- C++ entry points: `Runtime::hotkey_supported()`, `register_hotkey(id, combo, on_hit)`,
  `unregister_hotkey(id)`, `hotkeys()` (snapshot of `[{id, normalized combo}]`). **UI-affine**: the
  registry is read and written only on the platform UI thread, direct calls from other threads return
  `WrongThread` (detail states the fix); Worker scenarios should use the built-in commands or post
  themselves via `platform().post`. `on_hit` fires exactly once on the UI thread; after
  `unregister_hotkey` returns that id no longer fires; a repeated id means replacement (unregister then
  register); everything is unregistered before Runtime destruction.
- Built-in commands (all `exec_on = Main`, capability same name as the command, denied by default, allowed
  explicitly by the application):

| Command | Payload | Returns |
| ---- | ---- | ---- |
| `hotkey.register` | `{"id":"show_main","combo":"Ctrl+Alt+M"}` | `"true"`; failures carry three-part detail |
| `hotkey.unregister` | `{"id":"show_main"}` | `"true"`; an unregistered id returns `"false"` (idempotent, no error) |
| `hotkey.list` | `{}` | `[{"id":"..","combo":".."}]` (combo in normalized text) |

- Hit event: `hotkey.pressed`, payload `{"id":"..","combo":".."}` (EventBus + IPC delivery, dispatched on
  the UI thread, decision point A②).
- Combo syntax (case-insensitive, `+` separated, whitespace allowed around tokens): at least one modifier
  from `Ctrl / Alt / Shift / Super` (`Win` / `Cmd` alias Super); exactly one primary key — a single letter
  or digit, `F1..F24`, or `Space / Enter / Tab / Esc / Left / Right / Up / Down` (`Return`, `Escape`,
  `Arrow*` are aliases). A bare key (no modifier) is `InvalidArgument` outright. `parse_hotkey_combo` /
  `format_hotkey_combo` satisfy `parse(format(c)) == c` (modifiers ordered Ctrl→Alt→Shift→Super); table
  driven cases in `tests/hotkey_combo_test.cpp`.
- Platform semantics and boundaries (honest per tier, overview in `docs/capability-matrix.md` §3.12,
  English copy in [capability-matrix.md](capability-matrix.md)):
  - **Windows**: message-only host window + `RegisterHotKey`; occupied by another process returns
    `Conflict` (`ERROR_HOTKEY_ALREADY_REGISTERED`); system auto-repeat passes through (a repeat triggers a
    callback).
  - **macOS**: session-level `CGEventTap` **bypass listening** (keys are not swallowed). Registering
    requires Accessibility / Input Monitoring permission: without it the result is `Forbidden` (detail
    points to the authorization path), never a fake success. **Known difference**: bypass listening cannot
    detect the same combo held by another process, so several applications registering one combo all fire,
    unlike the grabbing semantics on Win/X11; cross-process "occupied" is not an error on macOS. Blocking
    inside the tap callback is forbidden (the system disables a timed-out tap automatically; the
    implementation re-attaches); auto-repeat is filtered inside the callback so repeats do not fire;
    `F21..F24` have no standard keycodes and return `NotSupported`.
  - **Linux/X11**: `XGrabKey` on the root window, four modifier variants per combo (bare/Lock/Mod2/
    Lock+Mod2) masking case and numpad-state differences; any `BadAccess` rolls back the whole group and
    returns `Conflict`, never a partial registration; a KeyPress without a matching KeyRelease counts as
    auto-repeat debouncing. **Wayland sessions are not supported**: `hotkey_supported()` is false and
    registration returns `NotSupported` (XWayland grab semantics are incomplete; better not to offer than
    to fake support).
- Conflict wording has three parts (what happened + concrete value + what to change): the same combo held
  by another id inside this process → `Conflict` naming the holder id; a backend registration failure →
  advice per backend semantics (change the combo / free the holder / authorization path). System-reserved
  combos such as Ctrl+Alt+F1..F6 follow the holder's semantics, with the same error reporting shape.

### Autostart (built-in commands `app.autostart_*`)

Autostart switch (#8 WP2): Runtime guard + application identifier resolution + the
`app.autostart_set|get` command plane and per-backend system registration.

- C++ entry points: `Runtime::autostart_supported()`, `set_autostart(enable, extra_args = {})`,
  `autostart_enabled()` (`std::optional<bool>`). **UI-thread gating**: `set` off the UI thread returns
  `WrongThread` (detail states the fix), `autostart_enabled()` answers `nullopt` off-thread and logs
  `autostart.wrong_thread` — never touching system state across threads, never fabricating. Whenever a
  backend cannot answer (capability unimplemented, identifier not injected, read error) it returns
  `nullopt` / a NotSupported error and **never disguises "unknown" as `false`**.
- Application identifier: injected once by `Platform::configure_autostart(app_id)` during
  `Runtime::initialize`, resolved with the same rules as the WebView2 user-data directory
  (`RuntimeConfig.app_id` first, falling back to `crash_app_id`; if both are empty `set` fails with
  `InvalidArgument`). Windows = the HKCU Run value name; Linux = the autostart desktop entry file name;
  macOS = `SMAppService.mainApp` located by bundle identity, no injection needed
  (`configure_autostart` is a default no-op).
- Built-in commands (all `exec_on = Main`, capability same name as the command, denied by default, allowed
  explicitly by the application):

| Command | Payload | Returns |
| ---- | ---- | ---- |
| `app.autostart_set` | `{"enable":true,"args":"--minimized"}` (args optional string) | `"true"`; failures carry three-part detail |
| `app.autostart_get` | `{}` | `{"enabled":true|false}`; when the backend cannot answer, a `NotSupported` error — no fake `false` |

- Real-state readback contract: `autostart_enabled()` / `app.autostart_get` reach the system truth on every
  call (registry / login item / desktop file), **with no in-process cache** — if the user deletes the login
  item or GPO/MDM wipes it, queries must flip honestly (the contract test `tests/autostart_test.cpp` uses
  "every query reaches the backend" as a mutation-must-turn-red anchor). `set` is idempotent:
  `enable=true` always overwrites (including args changes), `enable=false` deletes and treats a missing
  entry as success (uninstallation leaves no residue).
- Platform semantics and boundaries (honest per tier, overview in `docs/capability-matrix.md` §3.13,
  English copy in [capability-matrix.md](capability-matrix.md)):
  - **Windows**: `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`, value data
    `"<full exe path>" <args>` (the exe is quoted, args appended as-is); readback compares paths
    case-insensitively — if the value points at another exe (same-named application reinstalled or moved)
    it reports `false` honestly, rewriting nothing and hiding nothing. HKCU is available in every desktop
    session with no prerequisite permission; enterprise policy wiping the entry after login falls under
    the "successful set != the system launches it" contract.
  - **macOS**: an `SMAppService.mainApp` login item, macOS 13+ only (12 and below return `NotSupported`;
    no SMLoginItem/LaunchAgent legacy fallback). **`extra_args` is ignored** — SMAppService cannot launch
    the main application with arguments, reported honestly instead of pretending parameters are supported.
    Status mapping: `Enabled` → true; `RequiresApproval` → true (registered, awaiting the user's approval
    under System Settings → Login Items; whether it launches depends on approval);
    `NotRegistered` / `NotFound` → false; unregistering a missing entry (POSIX `ENOENT`) counts as
    idempotent success.
  - **Linux/X11**: the XDG autostart desktop entry `$XDG_CONFIG_HOME/autostart/<app_id>.desktop`
    (falling back to `$HOME/.config`), written with a temp file plus rename so no half-written file
    remains; `Exec` = this exe's absolute path (quoted per spec when it contains whitespace) plus args
    verbatim. `app_id` passes a path-safety gate (rejecting empty, over-long, `..`, separators, control
    characters). Readback = the file exists and `Exec`'s first token points at the current
    `/proc/self/exe`. **Wayland sessions are not supported**: the documented scope is X11 desktop sessions;
    in non-desktop environments (no HOME/XDG_CONFIG_HOME) `set` returns Failed and `enabled` answers
    nullopt.
- Error wording has three parts (what happened + concrete value + what to change): `Forbidden` points to
  GPO/MDM investigation and installer-mediated writing; `InvalidArgument` points to the
  `[app].identifier` configuration field; `NotSupported` points to the supported desktop-session list. Log
  key: `app.autostart_set` (records enable/app_id on success).

### Window state persistence (`fns/kernel/window_state.h`, built-in commands `window.get_state` / `window.apply_state`)

Window geometry persistence (#8 WP3, decision C = the framework ships read/write, the application supplies
the path): restore during assembly, snapshots on close/exit, and the built-in command plane. Design
contract in [catchup-window-system.md](../catchup-window-system.md) §3.3.

- Configuration: `RuntimeConfig.window_state_file` (recommended under userData, e.g.
  `%APPDATA%\<app-id>\window_state.json`). **Empty disables the feature**: no restore, no snapshot, while
  the commands can still read/write geometry explicitly. With `restore_on_start` (default true) off,
  snapshots still accumulate and the application may restore later via `window.apply_state`.
- File shape = framework-private JSON (applications do not parse it): reuses `StateStore`'s atomic write
  (temp file + rename), key `"window.<index>"`, value = one serialized `WindowState`. `WindowState`:
  `{x, y, width, height, maximized, version}` — **physical pixels**, `width/height` are the client area
  (#18 §4 convention), `x/y` are the outer frame's top-left corner, anchored to the primary screen origin
  (no secondary-monitor id matching).
- Corruption tolerance (never partially applied): a `version` mismatch / any record failing to parse / an
  entirely invalid file = **the whole set falls back to defaults** (not a single record applied) plus a
  `window.state_corrupted` log (reason distinguishing store_load_failed / entry_invalid). A first launch
  with no file is silent.
- Restore order: the file is read inside `initialize`, before the first `add_window`; during assembly each
  window is applied after `create_window` (clamp first, then Move/Resize). On success
  `window.state_restored` is published with payload `{"index":N,"clamped":bool}` — the page is not loaded
  yet at that point, so the event reaches the EventBus/existing bridge only and is deliberately not
  replayed.
- Snapshot order: recorded into the closed-window table and written to disk at the moment of
  `close_window` (geometry cannot be read after the native window is destroyed); `run()` rewrites
  everything at wrap-up (live windows from current geometry, closed windows from their at-close record).
  Persistence triggered off the UI thread is skipped and logged as `window.state_persist_skipped`
  (geometry reads/writes are gated to the UI thread, per the three backends' native query thread
  constraints).
- Clamp rule (`clamp_window_state` is one shared pure function): if the restored rectangle's vertical
  overlap with any monitor's **work area** (`MonitorInfo.work_*`, falling back to full screen geometry
  when a backend cannot answer) is at least 64px (a grabbable title bar) → keep it; otherwise translate to
  the primary screen's work-area centre, preserving the `maximized` flag. `MonitorInfo` gained
  `work_x/work_y/work_width/work_height` (Win = `GetMonitorInfo.rcWork`, mac = `visibleFrame`, X11 =
  `_NET_WORKAREA`, keeping 0 and falling back to full screen when absent).
- Built-in commands (all `exec_on = Main`, capability same name as the command, denied by default, allowed
  explicitly by the application):

| Command | Payload | Returns |
| ---- | ---- | ---- |
| `window.get_state` | `{"index":N}` optional (defaults to the calling window's context) | `WindowState` JSON (live geometry, not a snapshot) |
| `window.apply_state` | Full `WindowState` JSON + optional `"index":N` | `{"applied":bool,"clamped":bool}`; an invalid payload / version mismatch returns `InvalidArgument` (never silently swallowed) |

- Table-driven cases in `tests/window_state_serialize_test.cpp` (clamp boundaries / serialize round-trip)
  plus `tests/window_state_test.cpp` (FakePlatform ordering / whole-set corruption fallback / command plane).

### Frameless windows and transparency (built-in commands `window.set_drag_regions` / `start_drag` / `maximize` / `unmaximize`)

Frameless + drag regions + transparency (#8 WP4, decision D② = explicit APIs, no CSS
`-webkit-app-region` compatibility layer; CSS dragging follows with #14). Design contract in
[catchup-window-system.md](../catchup-window-system.md) §3.4, platform tiers in
`docs/capability-matrix.md` §3.15 (English copy in [capability-matrix.md](capability-matrix.md)).

- Window creation: `WindowOptions.frameless` / `transparent` (default false = today's behaviour byte-for-byte
  unchanged). Windows = `WS_POPUP` base keeping `WS_THICKFRAME` on demand + `WS_EX_LAYERED` only when DWM is
  present (alpha-255 base, WebView2 background made fully transparent); macOS = **the "transparent title bar
  + full-size content" shape** (same approach as Tauri, preserving Cmd+W and menu key routing — a documented
  deviation from the literal borderless wording in §3.4, kept as an honest record); X11 =
  `gtk_window_set_decorated(FALSE)` + RGBA visual (opaque fallback without a compositor).
- Drag regions (client-area physical pixels, origin top-left): C++
  `Window::set_drag_regions(std::vector<Rect>)` uses replace semantics; the hit rule is the pure function
  `hit_test_frameless` (the outer resize band always outranks drag regions; the first containing rectangle in
  table order = Drag; an empty table = nothing draggable in the client area; buttons inside a region are
  handled by the frontend **splitting holes** — a probe landing in a hole means client area).
- **px × devicePixelRatio conversion**: frontend `getBoundingClientRect()` gives CSS pixels, which must be
  multiplied by `window.devicePixelRatio` and rounded before submitting (physical pixel contract). Example:
--8<-- "_shared/snippets/api/drag-regions-js.txt"
- Pointer events swallowed by the WebView never reach the native window/event stream — the frontend calls
  `window.start_drag` in the `mousedown` of draggable elements as a fallback (Windows = `SC_MOVE` modal loop;
  macOS = `performWindowDragWithEvent`; X11 = `begin_move_drag`).
- Built-in commands (all `exec_on = Main`, capability same name as the command, denied by default):

| Command | Payload | Returns |
| ---- | ---- | ---- |
| `window.set_drag_regions` | `[{x,y,width,height},…]` or `{"regions":[…]}` | `"true"`; any invalid element or more than 64 entries rejects the whole request with `InvalidArgument` (never partially applied) |
| `window.start_drag` | `{"index":N}` optional | `"true"`; unsupported backends return three-part detail |
| `window.maximize` / `window.unmaximize` | `{"index":N}` optional | `"true"`; `unmaximize` is idempotent (succeeds when not maximized) |

- Table-driven cases in `tests/window_frameless_test.cpp` (21-case hit table + parse snapshot invariants +
  command plane; the over-limit truncation mutation is a must-turn-red anchor).

### Frame protocol (`fns/ipc/frame.h`, `frame_codec.h`, `base64.h`)

- 20-byte fixed header: magic `"FNS1"`, version 1, type, flags, id, method length, payload length, all
  little-endian.
- Frame types: `Invoke / Response / Event / Error / Cancel / Hello`; flags:
  `kCompressed / kBinary / kOneWay / kChunked`.
- Single frame cap of 64 MiB.
- `encode(std::span<std::byte>, const FrameView&)` and `decode(std::span<const std::byte>)` do not retain
  input; returned views reference the caller's buffer.
- Error codes: `BufferTooSmall / BadMagic / UnsupportedVersion / InvalidType / FrameTooLarge / Truncated`.
- The WebView text channel carries binary frames as standard Base64: `base64_encode / base64_decode`.

### Frontend client (`fns/frontend/ipc_client.h`)

After `kIpcClientJs` is injected the page gets `window.__fns.invoke(method, payload, options)` and
`window.__fns.onEvent(handler)`; frame construction and parsing both happen on the JS side. Object
payloads in requests are `JSON.stringify`ed by the client, string payloads are sent verbatim; the event
callback's `payload` is raw text as well.

**The `invoke` layer does no automatic JSON parsing; the generated binding layer does.**
`window.__fns.invoke` and the npm client's `invoke` always resolve the raw frame text: a `std::string`
return value is ordinary text after `Value::to_json()` has its quotes removed; every other generated
command's return value (numbers, booleans, quoted 64-bit strings, structs) arrives as JSON text. Bindings
produced by `fns gen bindings` already append `.then((text) => JSON.parse(text) as T)` for non-string
return values (decision rules in [cmdgen-serialization.md](../cmdgen-serialization.md)); bypassing
bindings and calling `window.__fns.invoke` directly means converting yourself; natively registered
`CommandHandler`s return their `CommandResult::value` verbatim and the framework neither unquotes nor
serializes it. So for `invoke`, even if TypeScript declares `Promise<number>`, what arrives at runtime is
first a `string`; the generic is only a compile-time claim. When a typed value is needed the caller
converts explicitly according to its own return encoding:

--8<-- "_shared/snippets/api/invoke-parsing-ts.txt"

Do not call `JSON.parse` again on ordinary strings such as `greet`; they have no outer quotes. Through
bindings generated by `fns gen bindings` this conversion already happened: bindings for non-string return
values hand you the parsed, typed result.

`options.signal` accepts a standard `AbortSignal`: on abort the Promise rejects with `AbortError`, and a
`Cancel` frame is sent so the kernel discards the result. Every error object carries a `code`:
`cancelled` maps to `AbortError`, `timed_out` to `TimeoutError`, and `invalid_argument` / `not_found` /
`forbidden` / `not_supported` / `wrong_thread` / `conflict` / `failed` / `bad_request` to plain `Error`
objects with a `code`. When the error envelope's `detail` is non-empty it is used as the exception
message; do not branch on it programmatically. Every function produced by `fns gen bindings` passes
`signal?: AbortSignal` as its last parameter through to `invoke`
(`invoke<T>(name, payload, { signal })`).

--8<-- "_shared/snippets/api/abort-signal-js.txt"

## 6. Assets and security

### AssetProvider (`fns/kernel/asset.h`)

--8<-- "_shared/snippets/api/asset-provider.txt"

The directory provider rejects absolute paths and `..` escape; `app://` resolution percent-decodes and
rejects backslashes and out-of-root paths. Directory-style URLs (ending in `/`) map to `index.html`
inside that directory, and on a miss for an exact path the provider also tries `<path>/index.html`;
`mime_type_for` returns `text/html` for directory-style or extension-less paths.

### Embedded assets (`fns/kernel/asset_bundle.h`)

--8<-- "_shared/snippets/api/asset-bundle.txt"

An invalid manifest (out-of-root path, size mismatch, duplicate path, etc.) returns `nullptr`; when zstd
was not linked at build time, loading a Zstd entry returns empty rather than error data. Generated code is
produced by `fns embed`.

### CSP (`fns/kernel/csp.h`)

`kDefaultCsp` allows same-origin scripts and resources only; `kDevLoopbackCsp` additionally allows modules
and WebSocket for `127.0.0.1` / `localhost` only, for Vite HMR. `is_loopback_dev_url` accepts http/https
only with those two hosts (rejecting `0.0.0.0`, LAN addresses and other domains);
`select_content_security_policy(strict_policy, dev_mode, page_url)` decides the final policy: relaxation
applies only to a loopback address in dev mode, and strict mode and production paths always return the
strict policy. `inject_csp_meta` inserts a meta tag after the first `<head>`; `make_csp_asset_provider`
wraps HTML resources uniformly.

### Capability policy (`fns/kernel/security.h`)

--8<-- "_shared/snippets/api/capability-policy.txt"

`deny` takes precedence over `allow`; a command's `capability` field participates in the check.

## 7. Events, logging and observability

- `EventBus` (`event.h`): `subscribe(topic, handler)` returns a non-zero `SubscriptionId`, plus
  `unsubscribe` and `publish`; publishing copies the handler list, so unsubscribing inside a callback is
  safe.
- `Metrics` (`metrics.h`): counters and gauges are thread safe, `snapshot_json()` outputs
  `{"counters":{...},"gauges":{...}}`; `metrics()` returns the process-wide default instance.
- Logging (`log.h`): `LogLevel`, `LogRecord`, `set_log_sink`, `set_log_level`,
  `log_info/log_warn/log_error`; `format_log_record` produces single-line JSON.
  `install_file_log_sink(path, max_bytes, max_files)` installs a rolling file sink (JSON Lines, rotated by
  size).
- Crash (`crash.h`): `CrashReport`, `format_crash_report`, `install_crash_handler(app_id, dump_dir)`,
  `uninstall_crash_handler()`; `set_crash_context` / `set_crash_window` / `record_recent_command` are
  filled by Runtime with version, platform, current window and recent commands. Reports are written to
  `crash-<app_id>-<pid>.json` (appended when the same process re-enters the handler, never overwritten),
  and Windows also produces a same-named `.dmp` minidump. A report contains the application identifier,
  version, platform, current window, time, exception/signal code, the last 16 IPC commands and available
  stack frame addresses (a Windows minidump can recover symbolized stacks). The handler catches the host
  process's unhandled exceptions and fatal signals only; it does not isolate renderers — renderer crashes
  go through `webview.crashed`.
- Restart reads: `read_last_crash(dump_dir, app_id)` returns the newest `crash-<app_id>-*.json`; Runtime
  reads it during `initialize`, exposes it through `last_crash()`, and publishes `crash.recovered`
  (payload is the raw JSON). Because the event is published during `initialize`, subscribers handling it at
  startup must subscribe on `events()` before calling `initialize`. An empty `crash_dump_dir` writes to
  stderr only, with no read and no recovery event; an empty `crash_app_id` disables the handler, and an
  empty `crash_app_version` falls back to `kVersionString`.
- Kernel event topics: `webview.crashed` (window index), `crash.recovered` (raw JSON),
  `instance.forwarded` (argument JSON array), `deep_link.opened` (raw URL), `file.opened` (path JSON
  array), `window.close_requested` (`{"index":N}`), `window.closed` (`{"index":N}`, real window close),
  `app.quit_requested` (`{}`), `app.session_end`
  (`{"phase","reason","source","cancelable","critical","proceeding"}`), `accessibility.changed`
  (preference JSON), `menu.command` (command id), `hotkey.pressed` (`{"id","combo"}`, dispatched on the UI
  thread, see §5 "Global hotkeys").

## 8. Configuration, state and i18n

- `parse_app_config` (`config.h`) / `load_app_config` (`config_binding.h`): parse a subset of
  `Fenestra.toml` into `AppConfig`. Errors are line-numbered `ConfigError` (`kind + line + message`, with
  `to_string()` printing `line N: ...`).
- `apply_runtime_options` (`config_binding.h`): applies the declared window/security/instance/crash/runtime
  sections, plus `[app].identifier` and `[webview].user_data_dir`, to `RuntimeConfig` (entry is spliced into
  `app://localhost/<entry>`; undeclared string fields keep their defaults). **It does not apply
  `[permissions]`, `[about]`, `quit_guard` / `exit_on_last_window_closed`, `[update]`, `[plugins]` or
  `[host]`**: the current configuration structure has no `[about]` or quit-guard fields, and the other
  parsed sections still need separate application code wiring. In particular, do not assume writing
  `[plugins]` starts the host automatically.
- `apply_permission_options` (`config_binding.h`): applies `[permissions]` to `CapabilityPolicy` —
  `default_allow` sets the default, then the allow list and deny list are written in order (deny last, so a
  same-named deny overrides an allow). Capability names are validated during parsing (letters, digits,
  `.`, `_`, `-` only), invalid names raise `invalid_argument` with the line number, so typos do not fail
  silently. Like `apply_runtime_options`, it requires an explicit application call; the framework does not
  wire it automatically.

The full configuration example currently accepted by the parser (**parsable does not mean automatically
applied**; see the boundary in the previous item):

--8<-- "_shared/snippets/api/fenestra-toml-full.txt"

Validation rules:

- Unknown `[section]`s, unknown keys inside known sections, top-level key/value pairs, a missing `=` and an
  unclosed section all error directly, with 1-based line numbers;
- `window.width/height` must be positive integers; boolean fields accept only `true/false/on/off/1/0`;
- `security.allowed_connect_origins` entries each go through `normalize_connect_origin`, rejecting paths,
  credentials, wildcards and invalid ports;
- `package.formats` allows only `zip/tgz/deb/dmg/msi/appimage`;
- `update.enabled = true` requires an `http(s)` `endpoint`, and `channel` allows only `stable/beta`;
- `plugins.signature_policy` allows only `require/allow-unsigned`; `public_key` must be 64 hex characters
  (optionally with an `ed25519:` prefix), and when `[plugins]` is declared explicitly with `enabled = true`
  the `require` policy must also supply a public key;
- `plugins.max_restarts` / `host.max_memory_mb` / `host.max_cpu_seconds` / `host.heartbeat_ms` are
  non-negative integers, `startup_timeout_ms` / `command_timeout_ms` positive integers;
- `identifier` allows only letters, digits, `.`, `_`, `-`;
- `shell.max_output_bytes` / `shell.timeout_ms` are positive integers; each `[[shell.allowed]]` needs `name`
  (letters, digits, `.`, `_`, `-`) and `path`, `resolve` accepts only `fixed`/`path`, the `args` array must
  be closed, and placeholder segments must be written `{non-negative integer}`;
- each `[http] allowed_hosts` entry must be an exact `http(s)://host[:port]` origin (rejecting paths,
  queries, credentials, wildcards and invalid ports), and `max_response_bytes` a positive integer;
- each `[[package.resources]]` needs `src`, and when `src` is present `dest` is required; both must be
  relative paths (absolute paths, drive letters, UNC and `..` segments are rejected — `src` escaping the
  project root or `dest` escaping the application directory is an injection surface), and `dest` must not
  repeat across entries;
- list keys (`permissions.allow/deny`, `security.allowed_connect_origins`, `package.formats`,
  `[[shell.allowed]].args`, `[http].allowed_hosts`) accept both a comma-separated string (a bare string or a
  whole quoted legacy shape) and a TOML array; array forms are split with quote awareness, so commas inside
  quoted items stay in the item.
- `StateStore` (`state.h`): JSON key/value state, `load / save / get / set / erase / size / path`; saving
  writes a temp file then replaces atomically.
- `Translator` (`i18n.h`): `add_messages`, `load_file(locale, key=value file)`, `set_locale`,
  `set_fallback`, `tr(key)`; lookup order is current locale → fallback locale → key.

## 9. System integration

| Header | Key API |
| ---- | ---- |
| `system.h` | `platform_name()`, `system_snapshot()`, `list_monitors()`, `parse_deep_link(url, scheme)`, `SystemWatcher` |
| `tray.h` | `TrayIcon`: `supported / show / hide / visible / set_tooltip / set_menu / on_activate / on_command` |
| `menu.h` | `MenuItem`, `MenuBuilder`, `validate_menu`, `find_menu_item`, `count_menu_commands`; command ids are unique across the whole tree; `StandardEditCommand` and `MenuBuilder::standard(...)` generate items that go through the native editing channel (ids `standard.*`, no `menu.command` published) |
| `clipboard.h` | `make_cf_html(html, source_url = {})`, `parse_cf_html(data)`: building and fragment-parsing Windows `HTML Format` (CF_HTML) payloads, offsets computed in UTF-8 bytes |
| `notification.h` | `Notification{title, body, silent}`, `valid_notification` |
| `diagnostic.h` | `Diagnostic::forbidden(capability)` / `navigation_intercepted(url, reason)` / `csp_violation(url, directive)` / `asset_miss(path)`: unified detail wording (three parts: symptom + value + field to fix); `log_event(event, url, reason, hint)` emits structured `{url, reason, hint}` logs with event names `navigation.intercepted` / `csp.violated` / `asset.miss`; `report(sink, ...)` writes the log and forwards the same event to the frontend through the sink (registered via `WebView::on_diagnostic`, payload `{url, reason, hint?}`, whether to display it is the application layer's call); `csp.violated` on WebView2 / WKWebView is reported through a `securitypolicyviolation` listener injected at document-creation time (`reason=blocked_by_policy`); on WebKitGTK < 2.44 it is observable through renderer console messages (`reason=renderer_console`; the API was removed in 2.44, so that path is left empty rather than faked) |
| `dialog.h` | `FileDialogOptions{title, default_path, filters, multi_select, directory, save, default_extension}`, `FileDialogResult{confirmed, paths}`, `valid_file_dialog_options`; dialogs are shown through `Runtime::show_file_dialog` |
| `secret_store.h` | `Secret{service, account, secret}`, `validate_secret`; reads/writes go through `Runtime` / `Platform` |
| `single_instance.h` | `SingleInstance(app_id)`: `acquire()` → `Primary / Secondary / Failed / Disabled`, `is_primary()`, `listen(handler)`, `forward(args)`, `release()` (give way: stop listening + release the lock, idempotent, §13.1) |
| `file_association.h` | `validate_file_association`, `plan_file_association`, `register/unregister_file_association(..., dry_run = true)` |
| `hotkey.h` | `HotkeyModifier`, `HotkeyKey`, `HotkeyCombo`, `parse_hotkey_combo`, `format_hotkey_combo`, `hotkey_key_name`, `hotkey_modifier_name`: pure-function parsing/normalisation of global hotkey combo text (syntax and platform boundaries in §5 "Global hotkeys", capability status in `capability-matrix.md` §3.12) |
| `protocol_registration.h` | `validate_protocol_registration`, `plan_protocol_registration`, `register/unregister_protocol(..., dry_run = true)`; dry-run by default, macOS registration requires the packaged Info.plist |
| `system.h` | Also contains `deep_link_from_arguments(args, scheme)`: extracts deep-link URLs from the command line (the Windows/Linux protocol launch shape) |
| `accessibility.h` | `AccessibleRole`, `AccessibilitySupport`, `AccessibilityPreferences`, `accessibility_preferences_json`, `accessible_name_script`, `tab_cycle_script`, `accessibility_bootstrap_script` |
| `plugin.h` | `kPluginAbiVersion`, `PluginHost`, `PluginEntry`, `Plugin::open/attach`; stable C ABI, `FNS_PLUGIN_EXPORT` |
| `plugin_host.h` | `PluginHostOptions` (signature, `PluginHostLimits`, logging and heartbeat), `PluginHostProcess::launch/attach/detach/alive/healthy/degraded/kill`; independent-process host client (details in [plugin-host.md](../plugin-host.md)) |
| `plugin_protocol.h` | `kPluginHostProtocolVersion`, handshake/load message codecs, `PluginCommandInfo`; the wire protocol between the main process and `fns_plugin_host` |
| `plugin_signature.h` | `PluginSignaturePolicy` (`AllowUnsigned`/`Require`), `PluginSignatureOptions`, `verify_plugin_signature`; Ed25519 verification of plugin bytes, signature file `<plugin>.sig` |
| `database.h` | Optional SQLite: `Database::available/open`, `execute`, `query`, `last_insert_row_id` |

For clipboard (plain text / HTML / PNG) and the keychain, unsupported platforms return `false` /
`nullopt`; `Platform::post` is the only recommended way to switch worker-thread results back to the UI
thread.

File dialog path encoding: `FileDialogOptions::default_path` is a `std::filesystem::path`; on Windows the
prefilled file name and parent directory use `native()` wide characters directly, with no
`path::string()` round-trip; `valid_file_dialog_options` checks native characters inside `noexcept`, so
characters that cannot be represented do not trigger `terminate`. Full explanation in
[Getting Started · Windows non-ASCII paths](getting-started.md) and
[troubleshooting.md](../troubleshooting.md) ("Windows non-ASCII paths").

Plugin constraints (`plugin.h`):

- `register_command` requires a name, a **non-empty capability** and a handler; an empty capability is
  rejected outright and fails `attach`, so the "empty capability means public command" hole no longer
  exists;
- registration is `ExecOn::Worker`, with `Plugin::AttachOptions::command_timeout_ms` controlling the
  timeout; timeouts are marked `TimedOut` by `CommandExecutor`, late results discarded and serial permits
  released;
- `Plugin::detach()` removes every command registered by that plugin; the destructor detaches before
  `FreeLibrary/dlclose` so the registry never points at unloaded code. A failed first registration rolls
  back the commands already added in the same attach.
- `Plugin::registered_commands()` returns registered names and capabilities so an independent-process host
  can report them back to the main process.

Independent-process host (`plugin_host.h`):

- `PluginHostProcess::launch()` starts `fns_plugin_host`, completes the `hello/ready` handshake and sends
  `host.load`; on load failure it returns `nullptr` and writes the host's error text into `error`.
- `attach()` registers plugin commands as `ExecOn::Worker` proxies with the same capability, timeout and
  same-name serial semantics as in-process plugins; a repeated attach or a duplicate command name rolls
  back. `CommandRegistry` must outlive the host object (or `detach()` must be called before its
  destruction), because destruction relies on it to remove proxies.
- A plugin crash only ends the host process: `alive()` becomes `false`, pending calls return
  `Status::Failed`, and the main process keeps running; the next proxy call rebuilds the host and reloads
  the plugin according to `PluginHostOptions::max_restarts`.
- Once consecutive rebuilds are exhausted `degraded()` is true and later calls fail fast;
  `restart_count()` returns the cumulative rebuild count, and a successful call resets the consecutive
  crash counter.
- Host protocol frames reuse `fns/ipc`'s 20-byte header, with control-plane methods `host.hello`,
  `host.ready`, `host.load`; frame layout, serialization cost and per-platform process creation are in
  [plugin-host.md](../plugin-host.md).
- `default_plugin_host_path(app_executable)` looks for `fns_plugin_host(.exe)` next to the application
  executable; the install rules place the host and the `fns` CLI in `bin`, so both ship with the
  application.

## 10. Command runtime (`fns/command_runtime.h`)

Used by `fns gen bindings` output:

- `fns::Error{message}`: the error type of `std::expected<T, fns::Error>` in generated code; the error
  message goes into the Error frame's `detail` with code `failed`. To specify another `StatusCode` or
  carry detail, register a command returning `CommandResult` and use `CommandError` directly.
- `fns::Value`: the JSON argument carrier, with `parse / from / error / is_error / to_json / view`.
- `Value::View::require<T>(key)` currently supports `std::string / int / bool / double` directly only;
  a missing key or type mismatch throws (converted to `failed` by the registry); `at(key)` returns a
  nested view. The `int` here is not a blanket term for all integers: `int64_t`, `uint32_t`,
  `std::size_t`, `std::optional<T>`, `std::vector<T>`, `std::map<K,V>` etc. have no generic `require`
  implementation.
- For parameters the generator classifies as structs, the adapter calls
  `Codec<T>::from(args.at("parameter name"))`; `Codec<T>` is only a template declaration, so applications
  must specialise it for their own structs — otherwise the generated file is produced but will not
  compile. `from` builds the parameter from a JSON view. Generation only validates that the struct is
  declared in the same header; it cannot check whether a specialisation exists, so specialisations remain a
  compile-time responsibility of the application.
- Return-value serialization rules (phase 2, details in
  [cmdgen-serialization.md](../cmdgen-serialization.md)): for `std::string` / `std::string_view` the frame
  text is the decoded raw string and bindings pass it through; **all other return types** produce JSON
  frame text and bindings emit `.then((text) => JSON.parse(text) as T)` (the decision basis is the C++
  return type — the 64-bit group is also `string` on the TS side but its frame text carries quotes and
  must be parsed). 64-bit integers (`int64_t`/`uint64_t`/`long long`/`std::size_t`, i.e. integer types with
  `sizeof==8`) go through `Value::from` as **quoted JSON strings** and map to TS `string`, full precision
  preserved; `bool` / integers up to 32 bits / `float` / `double` emit bare JSON values. Struct return
  values are **aggregate-serialized by the generator**: cmdgen emits `to_value(const X&)` in
  `fns::gen::detail` from the field table (dependency topological order, generated only when a struct is
  returned), so applications write no `Codec` for this. Field support matrix: narrow scalars, the 64-bit
  group, `bool`, `float`/`double`, structs declared in the same header (nestable),
  `vector<supported item>`, `optional<supported item>` (empty emits `null`, TS `T | null`),
  `map/unordered_map<std::string, supported item>`; types outside the matrix error at generation time.
  Tightened rules: `long` / `unsigned long` are **rejected outright** because of platform width ambiguity
  (both as parameters and returns); complex parameters still go through `Codec<T>::from` (see above), and
  64-bit parameters await a separate `require` extension. `void`, undeclared structs, and top-level
  `vector`/`optional` returns are still rejected.
- The generator is a lexical/grammar parser, not a complete C++ compiler: function declarations must be
  recognisable by it; complex macros, templates and overloads cannot be inferred with libclang semantics;
  unknown annotation keys in `FNS_COMMAND_ARGS(...)` now error at generation time (listing supported keys)
  instead of being silently ignored. After changing inputs, regenerate, compile and run `--check`.
- Context and interactive commands: when `fns::kernel::CommandContext` is declared as the **first
  parameter**, cmdgen excludes it from the payload and from the TS bindings, and the adapter injects
  `fns::kernel::current_command_context()` (by value or `const&` both work); appearing elsewhere or more
  than once fails at generation time. `FNS_COMMAND_ARGS(interactive = true)` generates
  `CommandEntry::interactive`, written to the descriptor at registration, and the IPC bridge and plugin
  host use it to waive that command's timeout deadline; the TS function still accepts a final
  `signal?: AbortSignal`, and user cancellation reaches the handler's `ctx.cancel` through a Cancel frame.
- `CommandEntry` field order matches the generated initializer list; `one_way` is currently hardcoded to
  `false` by the generator, and the one-way/chunked/compressed/binary bits of the frame flags do not yet
  have a complete transport implementation.

## 11. Auto update (optional, `fns/updater/*`)

Build switch `FENESTRA_ENABLE_UPDATER=ON` (`CMakeLists.txt:380`), depending on `fns_crypto` (TweetNaCl was neutralised into `crypto/`) and `fns_http`; Windows additionally links `version` (post-install version read-back) and `wintrust` (Authenticode), macOS additionally links `Security` / `CoreFoundation` (`SecStaticCode`). v2 follows the *shape* of electron-updater; the plan and per-stage acceptance live in `docs/updater-v2-rebuild-plan.md`.

**Two trust tiers (`UpdaterOptions::security_level`, default `Simple`)**: Simple = HTTPS + artifact SHA-512 + the operating system's own package signature, with a bare JSON manifest and no keys to configure; High layers an Ed25519 manifest envelope and the `release_seq` replay cursor on top. Both tiers share the same decision order, and **a signed manifest is always verified first regardless of tier**; Simple only adds the case where there is no envelope at all. Security framing: Simple is at parity with electron-updater, High adds manifest tamper-proofing that electron-updater does not offer.

> As of 2026-12-07 this section describes the **v2 module**. The original module is archived wholesale as `updater-back/` (gate `FENESTRA_ENABLE_UPDATER_BACK`, namespace `fns::updater_back`, every test name carrying a `_back` suffix) and serves only as a rollback position; the two manifest lineages are mutually incompatible (see below).

| Header | Contents |
| ---- | ---- |
| `error.h` | `UpdateError` (27 values incl. `None`), `to_string`, `error_detail` (the 7 codes that need an action hint, incl. `InsecureTransport` / `AuthFailed` / `PackageUntrusted`) |
| `version.h` | `Version{major, minor, patch}`, `parse_version` (exactly three segments, no trimming, no `v` prefix), `format_version` |
| `channel.h` | `ReleaseChannel{Stable, Beta}`, `parse_channel`, `channel_name`, `channel_accepts` (stable accepts stable only; beta accepts both) |
| `http.h` | The `HttpClient` abstraction (`get(url)` and a header-carrying `get(url, headers)` whose default falls back to the former), `StreamRequest` + `on_head`, `HttpHeaderEntry`, `AuthChallenge`, `make_system_http_client()` (WinHTTP / NSURLSession / libcurl, degrading to `UnsupportedPlatform` when missing), the 2xx delivery gate, `url_is_https`, `compose_request_headers` |
| `feed.h` | `FeedSource` (returns manifest text only), `make_http_feed_source()`, `make_static_feed_source()` |
| `electron_feed.h` | `electron_yml_to_v2_payload()` (pure conversion of an electron `latest.yml` into a v2 bare manifest body), `ElectronFeedOptions{feed_url, platform, arch, product, headers, auth}`, `make_electron_feed_source()` (injected as the `AutoUpdater` feed) |
| `manifest.h` | `SignedEnvelope` / `DecodedEnvelope`, `parse_envelope` / `decode_envelope`, `ManifestIdentity`, `kManifestSchema = 2` / `kManifestFormat = "fns-v2"`, `Artifact`, `UpdateInfo`, `ManifestProfile`, `make_v2_profile(product)`, `select_artifact` |
| `keyring.h` | `KeyPurpose{Manifest, Appcast}`, `SigningKey{key_id, purpose, public_key_hex}`, `Keyring` (validated at registration, no empty-keyring fallback), `verify_envelope` |
| `state.h` | `ReleaseCursor{seq, version}`, `CursorKey{product, format, channel}`, `ReplayVerdict{Accept, AlreadySeen, Rejected}`, `judge_release`, `ReleaseStateStore`, `make_in_memory_release_state_store()` / `make_file_release_state_store(path)`, `write_file_atomic` |
| `download.h` | `UpdateDownloader` (fetches by an already-adjudicated manifest + streaming SHA-512 + resume), `DownloadPolicy{headers, auth, require_https, trust}`, `DownloadResult{path, bytes, digest}`, `partial_path`, `DownloadProgress` |
| `apply.h` | `ApplyStrategy` (`pre_apply` veto -> `Cancelled`), `make_green_tree_strategy / make_nsis_strategy / make_app_bundle_strategy / make_appimage_strategy`, `apply_update(package, strategy)`, `relaunch(exe, argv)` |
| `install.h` | `PendingInstall{package, version, sha512_b64}`, `pending_install_path`, `write_pending_install / read_pending_install / clear_pending_install`, `verify_package_digest`, `DeferredInstallOutcome`, `install_pending_at_startup` |
| `events.h` | `UpdateEventKind` (9 kinds, incl. `Cancelled` = `update-cancelled`), `UpdateEvent`, `UpdateEventBus` with RAII `Subscription` |
| `pkg_sign.h` | `PackageTrust{Trusted, AdHoc, Unsigned, Untrusted, Unsupported}`, `PackageTrustPolicy{DigestOnly, RequirePlatformSignature}`, `package_trust_allowed`, `verify_package_signature`, `verify_package_trust` |
| `electron_compat.h` | `electron::kOnNextLaunch` (= `DeferredAtStartup`), `installPendingUpdateIfAvailable()`, `quitAndInstall()` - semantic aliases only, no second implementation path; the file header carries the electron API <-> fns API mapping table |
| `config.h` | `SecurityLevel{Simple, High}` (default `Simple`), the three `InstallPolicy` tiers, `UpdaterOptions` (incl. `headers` / `auth`) |
| `updater.h` | `AutoUpdater`: `check_for_updates()`, `download_update(info, platform, arch, progress, stop)`, `downloader()` |
| `async.h` | `download_update_async(updater, info, options)` -> the move-only handle `AsyncDownload` (`valid` / `done` / `cancel` / a repeatable `get`), `AsyncDownloadOptions{platform, arch, on_progress, on_done, bus}`, `DownloadDone` (WP-12 thin wrapper: the download source of truth remains `UpdateDownloader::download`) |
| `service.h` | `ServiceOptions` (backoff and relaunch parameters), `UpdaterService`: `tick / check_in_flight / start / stop / next_delay / quit_and_install / install_pending_at_startup / consecutive_failures / reset_failures` |

**The trust-root order is a hard constraint, identical for both tiers**: fetch the feed -> decode the envelope (anything signed is verified first) -> read identity -> profile parse -> channel filter -> cursor verdict -> advance the cursor only when allowed. Simple opens exactly one extra slot, "no envelope exists at all"; a registered key plus an unsigned manifest still returns `InvalidEnvelope`, otherwise "strip the signature" would be a legal downgrade. The profile runs after verification and the signature envelope never enters it; do not move parsing ahead of verification to save one decode. Digest and size validation are internal steps of the download/install orchestration, not separately callable public API.

**Simple-tier evidence and its known bounds**: all three must hold before anything is trusted - (1) the feed URL and the artifact URL are both HTTPS (otherwise `InsecureTransport`, and the request is never issued); (2) the artifact SHA-512 matches byte for byte (same rule in both tiers); (3) the package passes the operating system's own signature check before it reaches an installer (Windows `WinVerifyTrust` / macOS `SecStaticCode`). `verify_package_signature()` returns the decision table: `Trusted` and `Unsupported` are allowed, `AdHoc` / `Unsigned` / `Untrusted` all map to `PackageUntrusted`; container shapes that are not code objects (`.zip` / `.tar.gz` / `.AppImage` / `.dmg`) read as `Unsupported`, so a macOS `.zip` or a Linux AppImage under Simple is effectively "TLS + digest" - parity with electron-updater, not stricter. The HTTPS test runs on the **request URL**: the kernel `HttpResponse` carries no effective URL, so an `https -> http` downgrade redirect is not re-checked. Release-chain signing itself remains `fns-sign` plus CI; this module neither recomputes it nor signs on your behalf. **One consequence has to be read together with the release chain**: fenestra's own Windows artifacts are **unsigned** whenever the Authenticode credentials are absent (`fns release` records `skipped(no-credential)` for that stage and now also warns), while the default Simple tier is exactly the one that demands a package signature for `.exe`／`.msi` on Windows - connect the two and the project's own updater rejects the project's own package. So a Windows consumer relying on the default tier must either get the artifacts signed first (`FNS_ATS_*` or `FNS_SIGN_PFX_*`) or opt into `High` explicitly (High decides on the manifest digest alone). macOS `.dmg`／`.zip` and Linux AppImage are unaffected, they pass as `Unsupported` per the paragraph above.

**Manifest contract (the new v2 lineage)**: a single `manifest-feed.json` carries every platform and every artifact. The identity test is `schema == 2` **and** `format == "fns-v2"`; any mismatch returns `UnsupportedSchema` — **a v1 manifest (`schema: 1`) is explicitly rejected by the v2 module**, and v1 never claims a v2 manifest either. Payload fields: `version` (required), `release_seq` (required, `0` forbidden = local unreleased sentinel), `channel?` (absent = stable; when present only the literals `stable` / `beta` are accepted, anything else = `InvalidManifest`), `releaseNotes?` (optional, stored in `UpdateInfo::notes`; **there is no `notes` alias**), `files[]` (required, non-empty). Every artifact entry needs `url` plus a base64 `sha512` that decodes to exactly 64 bytes (not hex); `size?` is optional; an absent `platform?` = generic fallback. `select_artifact` takes the **first match** when a platform has several artifacts, so the order of `files[]` is a contract (installer before archive).

**Reading an electron `latest.yml` directly (`electron_feed.h`)**: an app already published through electron-builder can point at its `latest.yml` as the update source - inject `make_electron_feed_source(client, opts)` into the `AutoUpdater` feed slot, and everything afterwards (identity claim, channel, cursor, downgrade gate, download digest and package signature) runs the exact same path as a self-hosted manifest; the orchestration layer gained no second branch for this. The reader is a **lightweight YAML subset** that shares semantics with `scripts/gen_release_manifest.py:read_latest_yml` (`:133-179`): it takes the top-level `version` / `releaseNotes` and the `url` / `sha512` / `size` fields of `files[]` (unknown **scalars** are skipped so electron-builder can keep adding fields) and also accepts the electron-builder <=26 shape without `files[]`, synthesising one artifact from the top-level `path` plus `sha512`. Indented content outside `files[]`, nested fields inside an entry, an inline flow `files: [ ... ]`, a `releaseNotes: |` block scalar, a missing `url` / `sha512`, a digest that is not base64 or not 64 bytes, a non-decimal or overflowing `size`, a prerelease version and `0.0.0` all return `InvalidManifest` - failing loudly beats silently under-reading one artifact.

Four bounds, stated plainly: (1) **HTTPS is required regardless of `SecurityLevel`**, because an unsigned `latest.yml` cannot tell "the manifest was edited" from "the package was edited" on a plaintext channel, so the transport is that manifest's only authorship evidence; (2) it only holds under **Simple with no key registered** - with a key registered, or the tier set to High, a bare yml is `InvalidEnvelope`, so the adapter is not a bypass around the signed tier; (3) electron has no `release_seq` field, so the cursor sequence is packed from the version (`(major<<32)|(minor<<16)|patch`), which means this lineage **cannot express** "republish the same version number" (it reads as `AlreadySeen`), and `minor` / `patch` above 65535 is rejected; (4) `platform` / `arch` are stamped by the host (electron ships one yml per platform, nothing is guessed from file names), `stagingPercentage` is ignored so staged rollouts do not take effect on the fns side, and blockmap / byte deltas are not read. `ElectronFeedOptions::product` must equal `UpdaterOptions::product` (or both stay empty), otherwise the manifest is not claimed = `UnsupportedSchema`.

**Reserved slots for the third stage (framing only, no implementation)**:

- **`files[]` stays an array; it is not flattened.** One entry is `Artifact{url, sha512_b64, size, platform, arch}` (`manifest.h:58-66`; the base64 digest decodes to exactly 64 bytes, `size == 0` means the manifest omitted it). The future mount point for byte-level deltas (bsdiff / bspatch) and for blockmap **is a per-entry field in this slot** - the array itself does not move. Current state, stated plainly: blockmap and deltas are **never read**; the matching electron fields (`blockMapSize` and friends) are an **ignored** rather than rejected item (`electron_feed.cpp:225` skips unknown scalars inside an entry), so on an electron feed they neither take effect nor raise.
- **The download-strategy slot is a documentation-level reservation** whose framing name is `DownloadStrategy`. **No such symbol exists in the code** (zero hits across `updater/`), so this paragraph must not be read as claiming delta, multi-source or pluggable download strategies are implemented. What carries fetch policy today is `DownloadPolicy{headers, auth, require_https, trust}` (`download.h:32-37`) - all four fields answer "which artifact, fetched how", none answers "how the package is assembled".
- **The private-distribution seam is `AuthChallenge`**: the type at `http.h:41`, the assembly entry point `compose_request_headers` (`http.h:50-51`) - static `UpdaterOptions::headers` (`config.h:66`) are written first, the callback (`config.h:68`) appends or overwrites same-named entries, and a callback returning `false` means `AuthFailed` with the request never issued. **The manifest GET and the artifact download / resume share the same assembly**, proven by the four call sites: `updater.cpp:64` (native manifest), `feed.cpp:41` (the public HTTP source, see the next bullet), `electron_feed.cpp:324` (electron source), `download.cpp:217` (download and Range resume), so one integration covers both surfaces. The how-to-attach prose lives in the Chinese full manual (`README.zh-cn.md`, the private-source section covering request headers, the auth callback and the injected-source tier boundary); this section only pins the code anchors.
- **Credentials on an injected source (the boundary registered at `5f2a3e2` is now ruled on and implemented)**: when no `feed` is injected, `AutoUpdater` fetches the manifest itself (`updater/src/updater.cpp:64-67`, with the Simple-tier manifest HTTPS gate at `:60`), and the electron source does the same (`electron_feed.cpp:320-324`). The public `make_http_feed_source` **now takes optional credentials at construction** (`feed.h:28-31` = static headers plus an `AuthChallenge`, both empty by default): once credentials are given it runs the same assembly inside the source (`feed.cpp:41`) and hits the header-carrying `get(url, headers)` overload (`feed.cpp:44` / `http.h:62`), and a callback that returns false means `AuthFailed` with no request issued at all (`feed.cpp:42`). **With no credentials the behaviour is the old one, verbatim**: it still calls the header-less `get(url)` (`feed.cpp:38` / `http.h:58`), so the default posture is untouched. **What was deliberately not moved into the source is the tier semantics**: the Simple HTTPS-prefix manifest gate is only checked on the built-in path inside `AutoUpdater` (`updater.cpp:60`); any **injected `FeedSource`** - including `make_http_feed_source` - branches through `feed_->fetch()` (`updater.cpp:53-59`) and never passes that gate. A host that writes its own `FeedSource` therefore still owns transport and credentials: call the public `compose_request_headers` for headers and add its own TLS check if it needs one.
- **The security framing is not upgraded in wording**: Simple is **at parity** with electron-updater, High adds the manifest tamper-proofing and replay guarding electron does not offer - those two lines are literally the table in `electron_compat.h:20-21`. Defaults: `security_level = Simple` (`config.h:64`) and `DeferredAtStartup` (`config.h:57`). The three known narrowings of Simple are read from the "Simple-tier evidence and its known bounds" paragraph above and the two-tier README table verbatim; this section neither restates nor softens them. The `InsecureTransport` action hint is exactly "use HTTPS or switch to High" (`error.h:120-122`).

**The three install policies (`UpdaterOptions::install_policy`)**:

| Policy | electron side | Behaviour | Platforms that can be promised |
| ---- | ---- | ---- | ---- |
| `DeferredAtStartup` (**default**) | `autoUpdater.nextInstall()` / `electron::kOnNextLaunch` | After the download, quitting only writes a pending marker; the next startup installs first and then relaunches | Consistently promiseable on Windows / macOS / Linux |
| `ImmediateOnQuit` | - (no electron equivalent) | Applies immediately at quit time; a failure returns an error code and **does not silently record a pending marker** | Windows / macOS; the Linux AppImage in-place swap is not promised because of FUSE / bootstrap constraints |
| `RelaunchNow` | `autoUpdater.quitAndInstall()` / `electron::quitAndInstall()` | Installs and restarts; an empty `ServiceOptions::relaunch_exe` always returns `ApplyUnsupported` (never a silent no-op) | Only Windows has real-machine evidence today; other platforms are the host's own promise about strategy + relaunch |

Other `UpdaterOptions` defaults: `security_level = Simple`, `auto_download = false`, `poll_interval = 0` (= `UpdaterService::start()` returns `false` directly), `download_dir = "updates"`, `state_path = "updates/state.json"`, empty `headers`, no `auth`. Moving `SecurityLevel` to High also requires a registered `Keyring` public key; without one the first check fails with `KeyNotFound`. **Background polling and auto-download are off by default in the first round**; flipping a default requires its own later commit, after real-machine acceptance.

**Download and resume**: `UpdateDownloader` accepts only an `UpdateInfo` that passed the trust root, and applies its `DownloadPolicy` (request headers, the HTTPS gate, package trust). It writes `<url name>.<first 6 digest bytes as hex>.partial` first and renames atomically into `download_dir` once the digest matches. When the total size is known, the terminal progress event fires only after the digest check, the rename and the package-trust check all succeed (under Simple a failed trust check deletes the artifact and returns `PackageUntrusted`, so "downloaded" is never reported for a package that cannot be installed). On any of these four triggers, resume **falls back to a full re-download**: the server ignores Range and answers with a full 200 body, the 206 `Content-Range` echo disagrees with the on-disk prefix or the manifest `size`, the offset is out of range (416), or the finished byte count / digest does not match. Cancellation and plain network failure keep the usable prefix for the next attempt. Attempts default to `kMaxAttempts = 2`: the first may send a Range for the on-disk prefix, the fallback never does.

**The async download surface (WP-12)**: `download_update_async(updater, info, options)` (`async.h`) runs the synchronous entry above on a worker thread and returns the move-only handle `AsyncDownload`: `valid()` reports whether a download was actually started, `done()` is a non-blocking terminal check, `cancel()` latches the stop token (idempotent, it does not wait for the wind-down), and `get()` blocks until the terminal state and can be called repeatedly (the result is cached in the handle). **An empty handle never blocks**: a default-constructed handle reports `done()` as true, `get()` returns `Cancelled`, and `cancel()` is a no-op. The download source of truth remains `UpdateDownloader::download` -- this layer only starts a thread, converts to a `std::stop_token` and delivers the terminal state, so **the async result is cell-for-cell identical to the same synchronous call** (bytes, `path.filename()`, on-disk content, the whole progress sequence and the re-fetch count all match, with no extra request issued), and the trust order, the cursor advance point and the default tier never pass through this layer. **A cancellation emits `update-cancelled` only, never `error`**; the terminal state likewise does not go through the verification cell, so no artifact is promoted and the `.partial` prefix stays on disk for resumption. With `AsyncDownloadOptions::bus` set, event routing follows the same split as `UpdaterService::tick()` (`download-progress` -> the terminal kind), and the delivery order is pinned to **terminal event -> result stored -> completion callback**, so the event sequence is necessarily complete once the host wakes up from `get()` / `done()`. The callback and `on_progress` both run on the **worker thread**, so a UI host must post back to its main loop. **Lifetime**: destroying the handle means `request_stop` plus `join`; once the destructor returns the worker is guaranteed to have stopped (no dangling `this` or state). The price is that the wind-down time of a cancelled large package is charged to the destructor, so to wind down asynchronously call `get()` first and only then let the handle leave scope. When `bus` is non-null the host must keep the bus alive longer than the handle (same rule as `UpdateEventBus::Subscription`). v1 differs in name and shape (`AsyncDownload::task` plus `task.wait()` plus `DownloadOptions` versus v2 `AsyncDownloadOptions`), so migration touches call sites rather than semantics; the cross-platform evidence script is `updater/tests/async_download_test.cpp` (ctest case name `async_download`).

**The pending-marker order is hard**: `install_pending_at_startup()` = read marker -> recompute digest -> `pre_apply` / `apply` -> **clear the marker only on success**. When the digest mismatches or the install fails, the marker stays and the next startup retries; it is never silently swallowed.

**Event stream**: `UpdateEventBus` emits 9 kinds (`checking` / `up-to-date` / `available` / `download-progress` / `downloaded` / `applying` / `applied` / `update-cancelled` / `error`). Emission happens outside the lock, `Subscription` unsubscribe is idempotent, and subscriber exceptions propagate instead of being swallowed by the bus. `update-cancelled` and `error` are mutually exclusive: a host-side abort (`std::stop_token`) and an `ApplyStrategy::pre_apply` veto both emit the former, carrying the current `info` and the artifact `package` (for a vetoed startup install the `info` is empty and `package` comes from the pending marker, which itself is kept). Cancellation never counts toward `consecutive_failures()` and never raises the backoff.

**Cursor semantics**: the replay guard is keyed by the **`product + format + channel`** triple, and the v2 file format is not the v1 single-record format. The same sequence passes idempotently only when the version evidence matches as well; a store returning only `seq` and not `version` fails closed with the distinct `CursorVersionMissing`; the same sequence with a mismatching `version` returns `ReplayDetected`; a manifest below the running version returns `DowngradeRejected`; a channel mismatch returns `ChannelNotAllowed`. Duplicate detection stays in the orchestration layer — the store never decides whether to advance.

**Apply and relaunch**: installation requires the caller to select a strategy explicitly (there is no default-dispatch overload): silent Windows NSIS install with post-install version read-back, whole-directory replacement for portable trees, the macOS `.app` directory swap (`ditto` preserves signed resources), and Linux in-place AppImage replacement. `relaunch(exe, argv)` uses POSIX `execv` to replace the process, or Windows `CreateProcessW` + `ExitProcess`; **success never returns, returning means failure**, and `Runtime::release_single_instance()` must be called first. DEB/RPM explicitly go through system package managers; the framework does not own them.

> **Evidence status**: every v2 capability starts its account as "unverified" and is only upgraded after real-machine runs (Windows / macOS / Debian13); the release-chain side of manifest generation and signing is described in `code-wiki/en/12-ci-release.md` and the per-WP accounts in `docs/updater-v2-rebuild-plan.md`.

> dated re-check (2026-12-07, after WP-11): the `CMakeLists.txt` anchors in this section moved **+2** across the
> board. WP-11 only inserted one source line, `tools/cli/src/release_trust.cpp` (plus its comment), into the
> `fns_cli` source list at `:100-101`, so everything after it shifted while **no case count changed**. Measured:
> the module gate `option(FENESTRA_ENABLE_UPDATER)` :378 -> **:380**, the v2 block :379-580 -> **:381-581**,
> the 24 unit-test `add_test` span :426-576 -> **:428-578** (`electron_feed` :570 -> **:572**, `electron_chain`
> :576 -> **:578**), the contract `add_test(NAME release_chain_v2)` :610 -> **:612** (block :599-618 ->
> **:601-620**, the explicit "python3 missing" warning :600-604 -> **:602-606**, and the
> `if(TARGET fns-sign AND FNS_PYTHON3)` registration gate :605 -> **:607**), the tail of the updater source list
> `electron_feed.cpp@84ff572`:406 -> **:408**, `target_link_libraries(fns_updater ...)` :404 -> **:411** (Windows
> `version wintrust` :410-414 -> **:415**, macOS `Security` / `CoreFoundation` -> **:418**), the independent
> `fns-sign` gate at **:586-597** (option :586, `if` :587, `add_executable` :593, `endif` :597) and the archived
> `*_back` block at **:253-374** (option :252, `if` :253, `endif` :374). Counting `add_test(NAME` inside the v2
> block still yields **24**, so the "24 cases" figure elsewhere in this file stands. The per-cell re-measurement
> method and the full third-stage reservation note live in `code-wiki/08-updater.md` section 11.

## 12. Version

`fns/kernel/version.h`: `kVersionString` is currently `0.1.0`; the kernel, generator and update module
versions are independent of each other.

## 13. Lifecycle and threading constraints

1. `Runtime` must `initialize()` before windows/WebViews are taken; `assets()` is safe to call before
   initialization (empty provider).
2. WebView callbacks, tray callbacks and menu callbacks all fire on the platform UI thread; send
   worker-thread results back through `Platform::post`.
3. An `AssetProvider` must outlive the WebView it is bound to; `Runtime` destroys them in that order
   internally.
4. Crash rebuilds destroy and recreate the WebView and IPC bridge, so callers holding their raw pointers
   must re-fetch them.
5. UI-thread-affine Runtime APIs (`show_file_dialog` / `request_file_dialog` etc.) called on a Worker
   thread return `false` / a `wrong_thread` error code instead of crashing or failing silently; mark the
   command `thread = "main"` or post the request back to the UI thread through `ctx.runtime`. Command
   handlers always obtain the host and the source window through `CommandContext`; stuffing a `Runtime*`
   into an application-side global is not allowed.
