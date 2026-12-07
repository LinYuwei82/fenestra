# Platform Abstraction Layer (src/platform/)

> Interface source of truth: `include/fns/kernel/platform.h`; implementations: `src/platform/{windows,macos,linux,null}/` and `src/platform/http/`.

The platform layer funnels OS-specific capabilities — windows, WebViews, system integration — behind one pure-virtual interface `Platform`; the kernel (`src/kernel/`) depends only on that interface and never touches Win32/Cocoa/GTK APIs directly.

## 1. The Platform interface (`include/fns/kernel/platform.h`)

### 1.1 Windows and lifecycle (pure virtual)

| Method | Responsibility | Line |
| ---- | ---- | ---- |
| `info()` | returns `PlatformInfo{name, webview, supported}` | :66 (struct :23-27) |
| `create_window(const WindowOptions&)` | create a native window | :67 |
| `create_webview(Window&)` | attach a WebView to a window | :68 |
| `run()` | enter the platform main loop, return the exit code | :80 |
| `quit()` | request exit; callable directly from any thread, sets a flag when run has not started | :85 |
| `post(std::function<void()>)` | enqueue a task onto the UI thread | :142 |

### 1.2 WebView / threading (virtual with default implementations)

- `configure_webview_user_data(app_id, override_dir)`: ignored by default, only WebView2 uses it (:73-77)
- `running_on_ui_thread()`: defaults to true (headless environments count as the UI thread, :147)
- `simulate_webview_crash(WebView&)`: defaults to false (:151-154)
- `simulate_file_drop(...)`: defaults to false, implemented only on Windows (:158-162)

### 1.3 Exit and session end

- `set_exit_on_last_window_closed(bool)`: ignored by default (semantics comment :88-93)
- `set_quit_request_handler` / `quit_guard_supported()`: default false, implemented only on macOS (:96-107)
- `set_session_end_handler(SessionEndHandler)` / `session_end_query_supported()`: default false; **only Win32 can veto at the Query phase** (:110-117); `SessionEndPhase/Reason/Info` defined at :46-57
- `request_app_terminate()` (:121); `confirm_dialog` / `confirm_save_dialog`: degrade to a two-way choice by default (:125-138)

### 1.4 OS integration (all default to "unsupported", overridden per platform as available)

Accessibility (:166-167), tray (:172-178), notifications (:180), clipboard text/html/png (:182-189), keychain (:191-195), menu bar (:197), deep-link/file-open runtime push (:202-212, macOS only), file dialogs (:216-219), global hotkeys (:221-237), autostart (:239-260).

### 1.5 Factories and free functions

- `make_null_platform()` (:264), `make_win32_platform()` / `make_cocoa_platform()` / `make_x11_platform()` (:268-270). Declarations exist unconditionally; the header comment's "all placeholders currently" is a historical leftover — all three platforms have real backends (see §2), selection logic in §5.
- `platform_command_line_args(argc, argv)` (:272-276): on Windows obtains UTF-8 via `GetCommandLineW + CommandLineToArgvW` (fixing ANSI code-page corruption of Chinese paths on double-click), on POSIX copies argv directly.

## 2. Backend classes and factory definitions

| Backend | Class | Factory defined | WebView engine |
| ---- | ---- | ---- | ---- |
| Windows | `Win32Platform : win32_detail::AccessibilityPlatformBase` (`src/platform/windows/win32_platform.cpp:46`, STA `CoInitializeEx` in ctor :51) | `make_win32_platform()` @ `win32_platform.cpp:390` | WebView2 (`Win32WebView`, `win32_webview.cpp`) |
| macOS | `CocoaPlatform` (`src/platform/macos/cocoa_platform.mm`, `info()={"cocoa","wkwebview",true}` :251) | `make_cocoa_platform()` @ `cocoa_platform.mm:486` | WKWebView (`CocoaWebView`, `cocoa_webview.mm`) |
| Linux | `X11Platform : gtk_detail::AccessibilityPlatformBase` (`src/platform/linux/x11_platform_gtk.cpp:26`, `gtk_init_check` :28) | real: `make_x11_platform()` @ `x11_platform_gtk.cpp:303`; stub: `x11_platform.cpp:7-9` (`detail::StubPlatform("x11","webkitgtk")`) | WebKitGTK (`GtkWebView`, `x11_webview.cpp`) |
| Headless | `NullPlatform` / `NullWindow` / `NullWebView` (`src/platform/null/null_platform.cpp:67/11/28`, `info()={"null","none",true}` :69; `post` runs inline :83-87; implements `simulate_webview_crash` :91-102) | `make_null_platform()` :107 | none |
| Placeholder | `StubPlatform` (`src/platform/stub_platform.h:12-36`: create_window/webview return NotSupported, run returns 0) | — | none |

## 3. Three-platform capability matrix

Y = overridden implementation; — = falls back to the interface default (degrades). Line numbers refer to each platform's main file.

| Capability | win32 | cocoa | x11gtk |
| ---- | ---- | ---- | ---- |
| create_window / run / quit / post | Y `win32_platform.cpp:61/92/116/126` (message pump + `Win32TaskQueue`) | Y :253/287/300/314 | Y `x11_platform_gtk.cpp:39/77/95/115` (`g_idle_add`) |
| running_on_ui_thread | Y :110 | Y :324 | Y :88 |
| configure_webview_user_data | Y :87-90 (`environment_host()`) | — (no such concept) | — |
| exit_on_last_window_closed | Y :129 (WM_DESTROY live-window set) | Y :190 (`NSWindowWillClose`, excludes `TUINS*` IME windows :96-108) | Y :93 (`windows_` empty-set check) |
| quit interception (Cmd+Q style) | — | Y :198-213 (`quit_guard_supported()=true`) | — |
| session_end | Y :199-202 (`WM_QUERYENDSESSION`, veto possible at Query) | — | Y :110 (`x11_session.cpp`: SIGTERM/logind/GTK query-end, no veto) |
| confirm/save dialogs | Y :204/:254 | Y :221/:231 (`cocoa_dialog.mm`) | Y :190/:213 (`x11_dialog_gtk.cpp`) |
| file dialog | Y :312-314 | Y :428-430 | Y :242-244 |
| simulate_webview_crash | Y :130 | Y :328 | Y :130 |
| simulate_file_drop | Y :142 (synthetic CF_HDROP through IDropTarget) | — | — |
| accessibility | Y base class `win32_accessibility.cpp` | Y :389-401 direct override | Y base class `x11_accessibility_gtk.cpp` |
| tray/notifications/clipboard/keychain/menu bar | Y :147-186 delegating to `Win32System` (`win32_system.cpp`; clipboard `win32_system_clipboard.cpp`; credentials `CredWriteW/CredReadW/CredDeleteW` `win32_system.cpp:302-324`) | Y :341-380 delegating to `CocoaSystem` (`cocoa_system.mm`: NSStatusBar / UNUserNotification / Keychain `SecItem*` :378-409) | Y :143-182 delegating to `SystemIntegration` (`x11_system_gtk.cpp`: `GtkStatusIcon` :92-170, `notify-send` :193-199, libsecret only under `FNS_HAVE_LIBSECRET` :9-27) |
| deep-link/file-open runtime push | — (protocol launch goes through the new process's command line + single-instance forwarding, `platform.h:202-212`) | Y :417-426 (AppleEvent `kAEGetURL`/`kAEOpenDocuments`, `cocoa_deeplink.mm`) | — |
| global hotkeys | Y :323-328 (`RegisterHotKey`, `win32_hotkey.cpp:130`) | Y :439-444 (`CGEventTapCreate` session-level tap, `cocoa_hotkey.mm:128-140`) | Y :253-258 (`XGrabKey` + GDK filter, `x11_hotkey_gtk.cpp:209`) |
| autostart | Y :331-336 (HKCU `...\CurrentVersion\Run`, `win32_autostart.cpp:10,72-77`) | Y :451-455 (`SMAppService.mainApp`, macOS 13+, ignores extra_args, `cocoa_autostart.mm:13-48`) | Y :261-266 (`$XDG_CONFIG_HOME/autostart/<app_id>.desktop`, `x11_autostart_gtk.cpp:29-42`) |

## 4. Key mechanisms per platform

### 4.1 app:// asset-protocol interception (three paths, same semantics)

AssetProvider hit → 200 + MIME inferred from extension; miss → site `404.html` fallback → 404.

- **WebView2**: `CoreWebView2CustomSchemeRegistration(L"app")` with `TreatAsSecure=TRUE`, `HasAuthorityComponent=TRUE` (`src/platform/windows/webview2_environment.h:85-96`); `AddWebResourceRequestedFilter(L"app://*", ALL)` + `add_WebResourceRequested` (`src/platform/windows/webview2_asset.cpp:116-140`), `handle_request` replies via `asset_path_from_url` / `load_asset_or_404` (`:71-113`); unregistered at `win32_webview.cpp:165`.
- **WKWebView**: `setURLSchemeHandler:forURLScheme:@"app"` (`src/platform/macos/cocoa_webview.mm:30`), handler is `FnsAssetHandler` (`cocoa_delegates.h:15-64`); `loadHTMLString` baseURL `app://localhost/` (`cocoa_webview.mm:99`).
- **WebKitGTK**: `webkit_web_context_register_uri_scheme(context, "app", ...)` (`src/platform/linux/x11_webview.cpp:35`), handler at `:196-221` uses `webkit_uri_scheme_request_finish(_error)`; same base `app://localhost/` (:55).
- Kernel-side URL→path parsing and CSP injection: `src/kernel/asset.cpp:198` (`kScheme="app://"`), `src/kernel/csp.cpp:88-95`.

### 4.2 Renderer-process crash callbacks

- WebView2 `add_ProcessFailed` (four kinds: BROWSER/RENDER/RENDER_UNRESPONSIVE/FRAME_RENDER) → `notify_crash()` (`src/platform/windows/win32_webview.cpp:245-264`)
- WKWebView `webViewWebContentProcessDidTerminate` → `on_crash` (`src/platform/macos/cocoa_delegates.h:93-103`)
- WebKitGTK `web-process-terminated` (`src/platform/linux/x11_webview.cpp:31, 186-192`)

Process-level crash reporting (`src/kernel/crash.cpp`) is covered in [02 Kernel layer](02-kernel.md).

### 4.3 Single instance (note: implemented in `src/kernel/`, not the platform layer)

- Windows: named mutex `Local\Fenestra.<app_id>` for the duplicate check (`CreateMutexW` + `ERROR_ALREADY_EXISTS`, `src/kernel/single_instance_win32.cpp:94-105`) + `CreateNamedPipeW` duplex pipe forwarding later instances' command lines (:110-155); message = 4-byte big-endian length + body, cap `kMaxInstancePayload` (:66-75).
- POSIX (mac/linux shared): `flock(LOCK_EX|LOCK_NB)` on a temp-dir `fenestra-<id>.lock` file for the duplicate check (`src/kernel/single_instance_posix.cpp:110-133`) + `AF_UNIX` socket `fenestra-<id>.sock` for forwarding (:136-180); lock/listen fds are all `FD_CLOEXEC` (:36-37) so an updater `execv` relaunch does not misread itself as Secondary.
- Channel abstraction `single_instance_channel.h`; facade `SingleInstance` (`src/kernel/single_instance.cpp:70-128`); Runtime wiring `src/kernel/instance_runtime.cpp:77-106`.

### 4.4 File-naming conventions

- Windows: `win32_*` for the platform/system surface, `webview2_*` for the WebView-engine surface.
- macOS: all `cocoa_*.mm` (ObjC++; some declaration-only headers are `.h`, e.g. `cocoa_app_terminate.h`).
- Linux: `x11_*`, files that depend on GTK carry the `_gtk` infix.
- All three platforms split WebView functionality into the same four-piece set: `*_webview_{drop,pdf,eval,edit}`.
- Shared helpers: `src/platform/webview_csp.h` (CSP violation collection script and normalization), `src/platform/webview_accessibility.h`.

## 5. Backend selection logic

**There is no runtime backend probing/selection** — the platform backend is fixed at compile time, in two layers:

1. **Application layer**: `fns init` templates and repo examples use a three-way preprocessor branch to pick the factory (`tools/cli/src/templates_project.cpp:55-59`, `examples/platform_factory.h:10-17`):

   ```cpp
   #if defined(_WIN32)   → make_win32_platform()
   #elif defined(__APPLE__) → make_cocoa_platform()
   #else                 → make_x11_platform()
   ```

2. **CMake target layer** (root `CMakeLists.txt`):
   - `fns_platform_null` is always built (:543-545).
   - `if(WIN32)` → `fns_platform_win32` (source list :554-568, links `WebView2Loader.dll.lib/ole32/oleaut32` :572-573; helper functions `fns_copy_webview2_loader`, `fns_make_gui_app` :577-591); alias `fns_platform` (:593).
   - `elseif(APPLE)` → `fns_platform_cocoa` (:602-616; most `.mm` files force `-fobjc-arc` :617-627; links Cocoa/WebKit/Security/CoreServices/ApplicationServices/UTType/ServiceManagement :628-630); alias :634.
   - `else()` Linux: `pkg_check_modules(WEBKITGTK ... webkit2gtk-4.1)` (:639) + WebKitGTK 2.44 header-migration probe (:644-663) → on success builds the real backend with `FNS_X11_REAL=1`, optional libsecret → `FNS_HAVE_LIBSECRET=1` (:699-730); **when the dev packages are absent it automatically falls back to building only the stub** `x11_platform.cpp` (:732-734, configure output "X11 backend: stub"); alias :738.
   - Consumers of `FNS_X11_REAL`: `tests/platform_stub_test.cpp:10/49` assert real/stub behavior per macro tier.

## 6. HTTP transport layer (`src/platform/http/`)

Uniform implementation of the `HttpTransport` interface in `include/fns/kernel/http_transport.h` (`class HttpTransport` at :84-96 with send/stream paths; `make_system_http_transport()` declared at :100), shared by the kernel's `http_commands` and the updater (the v2 adapter `updater/src/http_system.cpp` only maps the module's own `HttpClient` onto this interface; UA = `fenestra-updater/2.0` at :13, redirect cap of 20 at :14 applied per request at :32, and no `timeout_ms` is passed so the platform-layer defaults apply). CMake selects a single file at compile time (`CMakeLists.txt:210-237`, producing the static library `fns_http` :239-245):

| File | Guard | Backend | Key points |
| ---- | ---- | ---- | ---- |
| `http_winhttp.cpp` | `#ifdef _WIN32` (:4) | WinHTTP | 64 KiB read chunks (:27); **process-level shared session `SharedSession`** (UA `fenestra-http/1.0`, :62-80) — root fix for the winhttp.dll per-session kernel-Event handle leak; factory :347 |
| `http_apple.mm` | `#ifdef __APPLE__` (:5) | NSURLSession | TLS via the system; a single `FnsHttpDelegate` serves both send/stream, adjudicating 3xx per `manual_redirects` (:36-77); CMake forces ARC (:206-209); factory :268 |
| `http_curl.cpp` | `#if !defined(_WIN32) && !defined(__APPLE__)` (:5) | libcurl | `StreamState`: stop_token cancellation, non-200 zero-delivery contract, `max_bytes` truncation (:22-30); factory :230 |
| `http_none.cpp` | same guard as curl (:5) | placeholder | `UnsupportedHttpTransport` returns `HttpError::UnsupportedPlatform` on every call (:14-25); CMake swaps it in for curl when `CURL_FOUND` is false (:219-221) |
