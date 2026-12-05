# 11 Testing and Quality Gates

> Tests are registered uniformly in the root `CMakeLists.txt` (tests/ has no standalone CMakeLists), executed via `ctest --test-dir build`; quality gates run in the CI `quality` job and in the `CONTRIBUTING.md` self-check list. Test counts differ per platform and are not cross-comparable (`platform_stub_test` etc. assert per `FNS_X11_REAL` tier).

## 1. tests/ category map (~85 entries)

### 1.1 Cross-platform unit/contract tests (registered in the `CMakeLists.txt:747-1314` range)

| Domain | Cases |
| ---- | ---- |
| kernel/lifecycle | `runtime_test`, `kernel_headers_test` (header self-containment), `runtime_close_test`, `main_thread_dispatch_test`, `quit_guard_test` |
| IPC/frames | `ipc_test`, `frame_codec_test` (+shared `frame_test_util.h`), `async_ipc_test`, `async_ipc_contract_test` (+`async_ipc_test_util.h`) |
| command system | `command_runtime_test`, `generated_registry_test` (validates the committed generated artifacts), `protocol_registration_test` |
| events/security/navigation | `events_security_test`, `event_forwarding_test`, `navigation_test`, `csp_test` (+`capability_test_util.h`) |
| config/state/i18n | `config_test` (includes a full-line-count validation case), `state_test`, `i18n_test`, `window_state_test`, `window_state_serialize_test` |
| assets | `asset_test`, `asset_bundle_test`, `dev_reload_test`, `dev_metrics_panel_test` |
| built-in command surfaces | `fs_commands_test`, `fs_write_guard_test` (source of truth `docs/fs-write-guard.md`), `http_commands_test`, `shell_commands_test`, `shell_exec_test` (+`shell_test_common.h`) |
| system domains | `system_test`, `system_ui_test`, `secret_store_test`, `log_file_test`, `observability_test`, `crash_test`, `single_instance_test`, `autostart_test`, `file_association_test`, `file_drop_test`, `dialog_test`, `about_test`, `accessibility_test`, `clipboard_rich_test`, `hotkey_test`, `hotkey_combo_test`, `menu`→`standard_edit_menu_test`, `window_frameless_test`, `pdf_export_test`, `webview_eval_test`, `webview_user_data_test`, `resource_leak_test` |
| toolchain | `cmdgen_test`, `cmdgen_phase2_test`, `icon_test`, `platform_stub_test` |
| plugins | `plugin_test`, `plugin_host_test`, `plugin_host_reload/restart_test`, `plugin_install/manifest/signature_test` (fixtures: `plugin_sample/bad_capability/crash/crash_once/reload.cpp`) → see [07 §5](07-plugin-host.md) |

### 1.2 Platform-specific tests

- **Cocoa `.mm`** (`CMakeLists.txt:1215-1243`): `cocoa_quit_guard_test`, `cocoa_quit_threading_test`, `cocoa_window_lifetime_test`, `hotkey_cocoa_tap_test`.
- **Linux/GTK/Xvfb** (:1188-1210): `gtk_window_lifetime_test`, `gtk_platform_lifetime_test`, `linux_session_removed_test` (`SKIP_RETURN_CODE 77` + `TIMEOUT 60`).
- **Win32** (:1248-1276): `win32_close_guard_test`, `win32_quit_threading_test`, `win32_window_lifetime_test`, `win32_file_drop_test`, `win32_file_drop_integration_test`.

Precedent reminder: files isolated by `#if _WIN32` **do not compile** on a mac laptop — local green ≠ the platform compiles; run include-order/syntax self-checks before pushing (backstopped by CONTRIBUTING and the CI matrix).

### 1.3 CLI script-driven tests (`cmake -P`)

`scripts/test_cli_{templates,gen,build_errors,package_resources,release,release_exec,package}.cmake`, registered by `CMakeLists.txt:979-1033` (shaped like `cmake -DCLI=… -DOUT=… -P scripts/test_cli_*.cmake`). `cli_release_exec` simulates the release chain with `.cmd`/PowerShell stubs (the Windows-port precedent: stubs must invoke the same tools at the same wording as the product).

### 1.4 e2e smoke (examples/ dual role: minimal runnable + acceptance)

`fns_add_e2e_test()` (`CMakeLists.txt:1416-1432`): env `FNS_STRICT_CSP=1`; on Linux adds `WEBKIT_DISABLE_COMPOSITING_MODE=1`, `WEBKIT_DISABLE_DMABUF_RENDERER=1`; `LABELS "e2e;gui"`, `TIMEOUT 120`; **on Windows wrapped by the `e2e_guard` launcher + `SKIP_RETURN_CODE 77`** (no interactive desktop goes gray, not red — see [06 §8](06-cli.md)). Registration range :1319-1369, 1434-1460:

`webview_smoke` (WebView2 loading), `ipc_smoke` (JS invoke→C++ round trip), `generated_smoke` (generated command→registry→IPC), `asset_smoke` (app:// directory assets + sub-script), `directory_smoke` (directory URL falls back to index.html, plus `concurrent_main.cpp`), `not_found_smoke` (404.html fallback), `multi_window_smoke` (two windows, independent IPC bridges), `async_ipc_smoke` (Worker+AbortSignal+timeout), `session_end_smoke`, `update_smoke`, `system_smoke`, `hello_window`, `leak_probe` (handle-leak diagnostic payload), `system_showcase` (comprehensive demo, with a visible frameless panel for screenshot evidence).

### 1.5 Leaks and acceptance

- `e2e_webview_leak` (:1508-1511), `e2e_cmd_plane_leak` (:1515-1518) — the latter is the regression criterion for the winhttp handle-leak root fix (fix in [04 §6](04-platform-layer.md) SharedSession).
- Windows real-desktop acceptance harness: `scripts/acceptance_windows.ps1` (single instance/deeplink, crash recovery, UIA, async IPC; `TIMEOUT 240`, :1497-1505; probe `examples/acceptance/uia_probe_win32.cpp`; report `docs/acceptance-windows-report.md`).

### 1.6 fuzz (`tests/fuzz/`)

- Shared fixture `fuzz_harness.{h,cpp}` (:40-98): frame decoding + Base64 canonicalize-and-reencode round trip + `check_cmdgen_parse`; criterion: **"no input may crash or trigger UB"**.
- Two entry points: `fuzz_libfuzzer_main.cpp` (`fns_frame_fuzz`, `-fsanitize=fuzzer,address`) and `fuzz_replay_main.cpp` (`fns_frame_fuzz_replay`, the seed-regression surface, runs with the regular test suite).
- 25 seeds in `tests/fuzz/seeds/`: `frame_*` 11 (bad length/bad magic/truncation/trailing bytes), `b64_*` 7 (padding/character set/non-canonical), `cmdgen_*` 6 (NUL/unclosed string/nested templates/unclosed attribute/line splicing).
- Nightly long runs: see [12](12-ci-release.md) `fuzz-nightly.yml`.

## 2. bench/ (performance baselines and history regression criteria)

- Metrics (`bench/fns_bench.cpp`): `startup_us`, `dispatch_ns` (100k rounds, :265-275), `wire_ns` (20k rounds, :280-289), `asset_ns`, `config_us`, `metrics_ns`, `rss_kb`, **control channel `ctrl_memcpy_ns`** (:201-205, same-dimension 64 KiB pure memcpy, bypassing kernel code).
- Absolute budgets (:46-52): startup 5000us, dispatch 5000ns, wire 50000ns, asset 20000ns, config 100us, metrics 1000ns, rss 102400kb; each takes the median, exceeding the threshold exits non-zero; `FNS_BENCH_NO_BUDGET=1` skips all, `FNS_BENCH_BUDGET=off` only warns (used by CI perf; the blocking criterion moves to the history ratio).
- History criterion (`scripts/bench_history.py` + `bench/history/history.jsonl`, format in `bench/history/README.md`): compared per-metric against the median of the most recent N (default 10) same-platform entries, ±30% only warns (hosted runners have 15~18x slow windows, absolute values are unreliable); **the blocking criterion = the normalized ratio `asset_ns / ctrl_memcpy_ns` exceeding the historical median × (1+tolerance)**, effective only with `--block-regression` (enabled in CI); fewer than 5 valid samples auto-downgrades to a warning. Design: `docs/perf-gate-history-median.md`; the criterion logic itself has a contract test `scripts/test_bench_history.py`.

## 3. scripts/ quality-gate inventory

| Script | Responsibility |
| ---- | ---- |
| `format.sh --check|--fix` | clang-format (`.venv-fmt` pinned to 21.1.8, same version as CI) |
| `check_line_limit.py` | 500-line cap for first-party sources; vendored code and `docs/evidence/` exempt (violations are fixed by splitting files, never by adding NOLINT) |
| `check_binary_size.py` | artifact size budget gate (default 3 MiB; CI perf passes 3145728) |
| `check_deprecated_apply.py` | forbids calling the deprecated single-argument `apply_update/relaunch` outside `apply_test.cpp` |
| `check_docs_i18n_parity.py` | zh/en doc pairs: include sequences equal entry by entry, both sides ban inline code blocks (code single-sourced in `docs/_shared/snippets/`), include targets must exist, H2 counts/anchor sets equal, no CJK characters in the English page |
| `gen_sbom.py` | deterministic SBOM (vendored dependencies + licenses) |
| `bench_history.py` / `test_bench_history.py` | benchmark history criterion / contract test of the criterion itself |
| `gen_release_manifest.py` | release manifest payload + optional fns-sign envelope |
| `sign_macos.sh` / `notarize_macos.sh` / `sign_windows.ps1` / `test_windows_signing.ps1` | signing/notarization chain / self-signed round-trip self-test |
| `package_appimage.sh` | AppImage via linuxdeploy (`--stage-only` for CI validation) |
| `acceptance_windows.ps1` | Windows real-desktop acceptance |
| `test_cli_*.cmake` | CLI behavior assertions (registered into CTest) |

## 4. Documentation and comment conventions

- User docs live in `docs/` (mkdocs site; zh/en pairs pass via snippet single-sourcing); `docs/evidence/` archives dated real-machine evidence (originals must never be transcoded/overwritten).
- Code comment discipline (induced from existing code): write only the "why" — destruction order, thread constraints, degradation reasons, precedent numbers (dogfood #N / issue #N) all live in comments; new first-party files stay <= 500 lines.
- Pre-commit self-check list in `CONTRIBUTING.md`; changes to generated artifacts must come with `--check` double-green (`examples/commands.h`→`generated/`, `examples/demo_commands.h`→`generated/demo/`).
