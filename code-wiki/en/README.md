# Fenestra Code Wiki (English)

**Fenestra** is a cross-platform desktop application framework in the spirit of Tauri, implemented in C++23: the kernel and backend logic are written in C++, the front end can use any stack that compiles to HTML/JS/CSS, and the runtime reuses the system WebView (WebView2 / WKWebView / WebKitGTK).

This Wiki is written for **people who read and change the code** (Code Wiki), organized one page per module; user-facing documentation lives in [`docs/`](../../docs) (the mkdocs site). All facts reflect the current working tree and carry `file:line` evidence. Chinese original: [`../`](../).

## Page index

| Page | Contents |
| ---- | ---- |
| [01 Architecture overview](01-architecture.md) | Layered structure, composition root, end-to-end data flow, dependency direction |
| [02 Kernel layer](02-kernel.md) | `Runtime`/`App`, command execution chain, error model, built-in command set, threading constraints and destruction discipline |
| [03 IPC frame protocol](03-ipc-protocol.md) | "FNS1" frame layout, codec API, error model, Base64 transport |
| [04 Platform layer](04-platform-layer.md) | `Platform` abstraction, three-platform backend matrix, app:// interception, HTTP transports |
| [05 Command binding generator](05-cmdgen.md) | `tools/cmdgen`: lexer → AST → validation → emitter pipeline |
| [06 fns engineering CLI](06-cli.md) | `tools/cli`: init/embed/build/dev/gen/icon/package/release |
| [07 Plugins and plugin host](07-plugin-host.md) | C ABI dynamic-library plugins, separate-process host, crash isolation |
| [08 Updater](08-updater.md) | `updater/` (v2): single signed feed, replay guards, download verification, three install policies, event stream, relaunch; `updater-back/` keeps v1 |
| [09 Frontend client](09-frontend-client.md) | `window.__fns` injection script, `@fenestra-js/client` npm package |
| [10 Build system and dependencies](10-build-system.md) | Root CMakeLists options/targets/dependency probes, CMakePresets, reproducible builds |
| [11 Testing and quality gates](11-testing-quality.md) | tests/, examples/ smoke, bench/, scripts/ quality tooling |
| [12 CI and release chain](12-ci-release.md) | Seven workflow files (including the updater-archive, soak, and notes-mirror nightly/ops files), signing/notarization, publishing and manifest system |

## Repository top-level layout

```
fenestra/
├─ include/fns/            # Public headers (kernel/ core API, ipc/ frame protocol, frontend/ JS client)
├─ src/kernel/             # Kernel implementation (composition root, commands, events, security, config, OS integration…)
├─ src/ipc/                # Frame codec, Base64
├─ src/platform/           # Platform backends: windows/ macos/ linux/ null/ http/
├─ src/host/               # Separate-process plugin host executable
├─ tools/cmdgen/           # Command binding generator (fns-gen)
├─ tools/cli/              # fns engineering CLI (init/embed/build/dev/gen/icon/package/release)
├─ tools/sign/             # fns-sign (Ed25519 manifest signing/verification)
├─ tools/e2e_guard/        # End-to-end guard tool
├─ updater/                # v2 updater module (optional, off by default)
├─ updater-back/           # v1 archive (FENESTRA_ENABLE_UPDATER_BACK, off by default)
├─ packages/fenestra-client/  # npm package @fenestra-js/client
├─ generated/              # Committed generated artifacts (command_registry.gen.cpp etc.)
├─ tests/                  # Unit tests + platform tests + fuzz
├─ examples/               # Smoke-acceptance samples per capability
├─ bench/                  # Benchmarks and history trend
├─ scripts/                # Quality gates, signing/notarization, packaging scripts
├─ packaging/              # NSIS installer script
├─ docs/                   # User documentation (mkdocs site)
└─ .github/workflows/      # ci / release / docs / fuzz-nightly
```

## One-diagram overview (dependency direction top to bottom)

```
┌──────────────────────────────────────────────────────┐
│ Frontend (any web stack)                             │
│   window.__fns (ipc_client.h)  +  bindings.gen.ts    │
└───────────────▲──────────────────────────────────────┘
                │ Base64 frames / WebView text channel
┌───────────────┴──────────────────────────────────────┐
│ Kernel src/kernel                                    │
│   Runtime (composition root) ─ CommandRegistry ─ CommandExecutor │
│   CapabilityPolicy · EventBus · AssetProvider · CSP  │
│   Config(Fenestra.toml) · SingleInstance · Crash/Log │
└───────────────▲──────────────────────────────────────┘
                │ include/fns/kernel/platform.h abstraction
┌───────────────┴──────────────────────────────────────┐
│ Platform layer src/platform                          │
│   win32/WebView2 · cocoa/WKWebView · x11/WebKitGTK   │
│   null (headless) · http (WinHTTP/NSURLSession/libcurl) │
└──────────────────────────────────────────────────────┘

Toolchain (offline, not part of the runtime):
  tools/cmdgen ──generates──▶ generated/*.gen.* + frontend TS bindings
  tools/cli (fns) ──drives──▶ init / embed / build / dev / package / release
  updater/ (optional static lib fns_updater)  updater-back/ (v1 archive fns_updater_back, off by default)  src/host (separate host process)
```

## Quick start

```bash
# Build framework + CLI (CMake >= 3.28, C++23 compiler; on Linux GTK3/WebKitGTK
# dev packages required, falling back to a stub when absent)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel

# Spin up a sample app with fns
export FENESTRA_ROOT="$PWD"
./build/fns init hello-fns          # plain / vue / react / …
./build/fns dev --dir hello-fns     # built-in Vite (127.0.0.1:5173, HMR)

# Tests and benchmarks
ctest --test-dir build --output-on-failure
cmake -S . -B build-bench -DFENESTRA_ENABLE_BENCH=ON && cmake --build build-bench
```

Full Windows/macOS commands plus zstd, signing, and release details: [README.zh-cn.md](../../README.zh-cn.md) (the full Chinese manual), [10 Build system](10-build-system.md), [12 CI and release chain](12-ci-release.md). The repository root [README.md](../../README.md) is the English landing page — the Chinese manual and the `docs/` pages stay the source of truth.
