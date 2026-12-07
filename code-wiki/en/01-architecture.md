# 01 Architecture Overview

> Evidence: `include/fns/kernel/runtime.h`, `src/kernel/`, `include/fns/kernel/platform.h`, `src/platform/`, root `CMakeLists.txt`. Per-module details: [02 Kernel](02-kernel.md), [03 IPC](03-ipc-protocol.md), [04 Platform](04-platform-layer.md).

## 1. Design paradigm: kernel + command gateway + web frontend

Fenestra follows the same three-tier paradigm as Tauri, but fully on C++23 with no Node/Rust runtime:

1. **Frontend layer**: HTML/JS/CSS produced by any web stack. By default `fns embed` compresses assets with zstd into the executable (single-file distribution); the `app://` custom scheme serves them.
2. **Command gateway**: C++ functions are declared with `FNS_COMMAND*` annotations; `fns gen bindings` (`tools/cmdgen`) offline generates the backend registry `command_registry.gen.cpp` and frontend TypeScript bindings; at runtime `CommandRegistry` + `CommandExecutor` dispatch calls.
3. **Kernel layer** (`src/kernel`): the composition root `Runtime` wires up windows, WebViews, the IPC bridge, capability policy, event bus, assets/CSP, configuration, crash recovery, and OS integration.
4. **Platform layer** (`src/platform`): three real backends plus a headless/stub fallback sit behind the pure-virtual `Platform` interface; the kernel never touches OS APIs.

Three architecture disciplines that run through the whole repo:

- **`std::expected` over exceptions**: hot paths do not rely on exception-based control flow; unified error codes `fns::kernel::Status` (`include/fns/kernel/status.h:12-21`), `Result<T> = std::expected<T, Status>` (:47-48).
- **One file <= 500 lines** (first-party files under change): hence many same-domain split files (`runtime_*.cpp`, `fs_commands*.cpp`, `single_instance_*.cpp`, `x11_webview_*`, etc.), enforced by `scripts/check_line_limit.py`.
- **Deterministic generated artifacts are committed**: `generated/*.gen.*` have stable ordering and no timestamps; `--check` detects drift (CI quality job).

## 2. Layers and dependency direction

```
App main() (fns init template / examples)
   │  builds RuntimeConfig + picks the platform factory (compile-time 3-way branch)
   ▼
fns::kernel::App ──thin forwarding──▶ fns::kernel::Runtime (composition root)
   │                              │ owns
   │                              ├─ Platform (unique_ptr, injected)
   │                              ├─ CommandRegistry / EventBus / CapabilityPolicy (value members)
   │                              ├─ CommandExecutor (worker thread pool)
   │                              ├─ AssetProvider wrapper chain (about → csp → directory/memory/embedded)
   │                              ├─ vector<WindowSlot>{Window, WebView, KernelIpcBridge, DevMetricsPanel}
   │                              └─ SingleInstance / Crash / Log / Metrics / Diagnostic / Tray / …
   ▼
KernelIpcBridge ◀──Base64 frames──▶ WebView text channel ◀──▶ window.__fns (page JS)
```

Dependencies are strictly one-way:

| Layer | May depend on | Forbidden |
| ---- | ---- | ---- |
| `src/kernel` | `include/fns/**` (incl. the `platform.h` abstraction) | directly including any win32/cocoa/x11 header |
| `src/platform/*` | kernel public headers + its own OS SDK | reverse dependency on kernel implementation |
| `tools/*`, `updater/`, `updater-back/`, `src/host` | `include/fns/ipc` (reuses the frame protocol), system APIs | not linked into the framework runtime (updater/updater-back/host are optional standalone targets) |

Platform backends have **no runtime probing**: application code selects `make_win32_platform()` / `make_cocoa_platform()` / `make_x11_platform()` at compile time via `_WIN32/__APPLE__/else` (`tools/cli/src/templates_project.cpp:55-59`); on the CMake side only the matching `fns_platform_*` target is built per platform and aliased to `fns_platform` (`CMakeLists.txt:758-957`, see [10 Build system](10-build-system.md)).

## 3. End-to-end data flow (the journey of one invoke)

```
(1) Page:   greet("Fenestra")                       [bindings.gen.ts]
(2) Page:   window.__fns.invoke → build 20B little-endian frame → Base64 → postMessage
            [include/fns/frontend/ipc_client.h:81-96, 207-215]
(3) WebView text channel (win32 WebMessageReceived / cocoa script handler /
   x11 script-message-received, message name uniformly "fns")
(4) Host:   KernelIpcBridge::handle → base64_decode → ipc::decode
            [src/kernel/ipc_bridge.cpp:124-147]
(5) Host:   lookup CommandRegistry → CapabilityPolicy check (deny by default)
            [ipc_bridge.cpp:149-178; security.cpp:23-32]
(6) Host:   branch: Main/sync_ok runs inline on the current thread; otherwise
   CommandExecutor submits to the pool (Pending→Running→Responded/Failed/Cancelled/TimedOut,
   late results discarded; same-name serial lanes; interactive exempt from timeout)
            [command_executor.cpp:61-411]
(7) Host:   sink callback hops back to the UI thread → Response/Error frame → encode → Base64
            → WebView::post_text [ipc_bridge.cpp:215-291]
(8) Page:   pending[id] settles; errors map by code to AbortError/TimeoutError/Error
            [ipc_client.h:148-204]
```

Events flow the other way: kernel `EventBus.publish` + `IpcBridge::send_event` → Event frame → page `onEvent` (diagnostic events `navigation.intercepted` / `csp.violated` / `asset.miss` share the channel).

## 4. Composition root and lifecycle

`Runtime(RuntimeConfig, unique_ptr<Platform>)` is the single wiring point (`runtime.h:47`). Key sequence (`runtime.cpp:117-260`; step-by-step detail in [02 Kernel layer §2](02-kernel.md)):

```
initialize(): crash context/recovery → single-instance decision → AssetProvider assembly →
  CSP selection → about/csp asset wrapper chain → register built-in commands (before window
  creation) → exit interception/session-end wiring → WebView user data dir → window state
  snapshot → first window add_window → accessibility polling → single-instance listener →
  cold-start external events → DevReloader

run():    show() per window → Platform::run() (enter the platform main loop)
          persist_window_state_snapshot() after it returns
```

**Destruction order is correctness**: the `Runtime` member declaration order is deliberately arranged (per-member comments in `runtime.h:412-471`) — the single_instance listener stops earliest, the executor must stop before the window slots, assets must outlive the WebViews, tray/watcher rely on "declared last, destroyed first". Async callbacks are guarded by two `shared_ptr<atomic<bool>>` tokens (`window_teardown_alive_`, `hotkey_alive_`) against "blocks queued onto the UI thread arriving after destruction".

## 5. Module map (who owns what)

| Module | Location | One-line responsibility | Details |
| ---- | ---- | ---- | ---- |
| Kernel runtime | `src/kernel/` | composition root, command execution, events, security, assets, config, OS integration, crash/log/metrics | [02](02-kernel.md) |
| IPC protocol | `include/fns/ipc/`, `src/ipc/` | "FNS1" frame codec + Base64 transport | [03](03-ipc-protocol.md) |
| Platform backends | `src/platform/{windows,macos,linux}` | window/WebView/app:// interception/OS integration, three impls + null/stub fallback | [04](04-platform-layer.md) |
| HTTP transports | `src/platform/http/` + `include/fns/kernel/http_transport.h` | WinHTTP / NSURLSession / libcurl / none, pick one | [04 §6](04-platform-layer.md) |
| Binding generator | `tools/cmdgen/` | annotated C++ headers → registry C++ + TS bindings (own lexer/AST, no libclang) | [05](05-cmdgen.md) |
| Engineering CLI | `tools/cli/` (`fns`) | init/embed/gen bindings/icon/build/dev/package/release | [06](06-cli.md) |
| Dynamic-library plugins | `include/fns/kernel/plugin*.h` | in-process plugins behind a stable C ABI | [07](07-plugin-host.md) |
| Plugin host | `src/host/` (`fns_plugin_host`) | separate-process isolation, proxy commands, crash rebuild/degrade | [07](07-plugin-host.md) |
| Updater | `updater/` (v2) + `updater-back/` (v1 archive, default OFF) | single signed feed + downgrade/replay guards + multi-artifact download verification + three install policies + event stream + relaunch | [08](08-updater.md) |
| Frontend package | `packages/fenestra-client/` | npm `@fenestra-js/client` (pure JS+types, no native bindings) | [09](09-frontend-client.md) |
| Generated artifacts | `generated/` | `command_registry.gen.cpp` etc., committed + `--check` anti-drift | [05](05-cmdgen.md) |
| Quality gates | `scripts/`, `.github/` | formatting/static checks/line limit/supply chain/bench regression/signing releases | [11](11-testing-quality.md), [12](12-ci-release.md) |

## 6. Key architectural decisions (distilled from code comments and docs)

1. **Reuse the system WebView instead of bundling a browser**: size and memory traded for implementation complexity; differences between the three engines are flattened by the `WebView` abstraction and shared helpers such as `src/platform/webview_csp.h`; missing capabilities "degrade honestly, never fake" per comments (e.g. left empty when WebKitGTK >= 2.44 has no CSP violation hook).
2. **Binary frames + text channel**: the frame protocol is compact (20B header) and implementable with zero dependencies on both JS and C++ sides; reusing the WebView message channel avoids the permission and CSP problems of a self-built socket.
3. **Security deny-by-default**: `CapabilityPolicy` defaults to `default_allowed_=false` (`security.cpp`); `app://` path normalization rejects `..`/backslashes/drive letters (`asset.cpp:87-116`); shell commands never build command-line strings (argument arrays, `shell_commands.h:17-20`); `fns dev` only allows loopback addresses.
4. **Cooperative cancellation, not hard kill**: `std::stop_token` runs through `CommandContext`; timeout/cancellation only guarantees "late results are discarded" and never forcibly interrupts a handler.
5. **Explicit capability degradation per platform**: default interface implementations mean "unsupported"; the frontend decides fallback paths from the `not_supported` error code and query APIs such as `accessibility_support()`; what can be intercepted (the Windows Query phase) vs what cannot (session-end notifications on the rest) are honestly declared in `platform.h:110-117` and `README.zh-cn.md` (the Chinese manual).
6. **Self-written lexer/AST in the offline generator**: no libclang dependency, guaranteeing reproducibility across the three CI platforms (`tools/cmdgen/`).

## 7. Run-mode cheat sheet

| Scenario | Command |
| ---- | ---- |
| Build the framework | `cmake -S . -B build && cmake --build build --parallel` (Windows: VS 2022 generator) |
| New app | `./build/fns init hello [--template vue|react|…]` |
| Development (HMR) | `./build/fns dev --dir hello` (built-in Vite pinned to 127.0.0.1:5173; `--no-vite` uses fingerprint polling) |
| Generate bindings | `./build/fns gen bindings src/commands.h generated [--ts-out frontend/src/generated] [--check]` |
| Embed assets | `./build/fns embed frontend generated/assets.gen.cpp` (zstd by default; `--compress=none` for debugging only) |
| Build the app | `FENESTRA_ROOT=$PWD ./build/fns build --dir hello` |
| Package/release | `./build/fns package --dir <app> [--targets …]`; `./build/fns release --dir <app> --dry-run|--yes` (stage machine + state.json resume) |
| Tests | `ctest --test-dir build -C Release --output-on-failure` |
| Benchmarks | `cmake --preset` + `fns_bench` (history-ratio regression gate via `scripts/bench_history.py`) |
| Quality gates | `bash scripts/format.sh --check`, `python scripts/check_line_limit.py`, `python scripts/gen_sbom.py` |

Full wording per scenario: the respective pages plus `docs/getting-started.md` and `CONTRIBUTING.md`.
