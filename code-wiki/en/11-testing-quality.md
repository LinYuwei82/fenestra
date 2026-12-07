# 11 Testing and Quality Gates

> Tests are registered uniformly in the root `CMakeLists.txt` (tests/ has no standalone CMakeLists), executed via `ctest --test-dir build`; quality gates run in the CI `quality` job and in the `CONTRIBUTING.md` self-check list. Test counts differ per platform and are not cross-comparable (`platform_stub_test` etc. assert per `FNS_X11_REAL` tier).

## 1. tests/ category map (registration range `CMakeLists.txt:960-1805`, gated by `FENESTRA_BUILD_TESTS`)

> `ctest -N` measured on this machine (macOS / `CMAKE_BUILD_TYPE=Release` / fresh configure), per gate tier: all three gates off **88**, `FENESTRA_ENABLE_UPDATER=ON` only **113**, v2+`FENESTRA_ENABLE_SIGN=ON` **115**, `FENESTRA_ENABLE_UPDATER_BACK=ON` only **99**, v2+archive+SIGN **126** (the three WP-9 cases `security_level` / `pkg_sign` / `cancel_event` add 3 to every v2 tier; the two WP-10 cases `electron_feed` / `electron_chain` add 2 more; the single WP-12 case `async_download` adds 1 more). Numbers are not cross-comparable across platform or tier.
>
> Dated anchor correction (2026-12-07, WP-10 round): the tier counts above were re-measured in five fresh `build-cnt10-*` trees; the previous account (88/110/112/99/123) belongs to the WP-9 era and stays in rebuild plan §20. Every other `CMakeLists.txt:NNN` reference on this page was measured against an older tree and has shifted down as sources and test blocks were inserted, so re-locate each by its literal text before quoting it - this round only measured and rewrote the updater cells (:378 / :426-576 / :599-618 / :251-372).
>
> Dated anchor correction (2026-12-07, WP-11 round): WP-11 inserted exactly one `release_trust.cpp` line (with its comment) into the `fns_cli` source list at `CMakeLists.txt:100-101`, so **everything after that point shifts +2**; the WP-10 account above (:378 / :426-576 / :599-618 / :251-373) is now an archive rather than a current value (:380 / :428-578 / :601-620 / :253-374). **Case counts unchanged**: 24 v2 unit cases, 1 contract case, and the five-tier counts 88/112/114/99/125 still hold (re-counted this round in the fresh `build-wp11` tree = 114). This round also re-measured the CLI registration range (:1245-1301, `fns-sign` gate :1286-1294) and the §1.1 heading - those were cumulative drift from earlier commits, not +2; every other non-updater cell still follows the rule above: re-locate by literal text before quoting.
>
> Dated count correction (2026-12-07, head-face round): the 88/112/114/99/125 above belongs to the **`5f2a3e2` baseline** - the `build-cnt10-*` trees were configured at 18:24 that day and predate the WP-12 case registrations. Re-measured this round in five fresh `build-cnt20-*` trees at head `5de7b1b` = **88 / 113 / 115 / 99 / 126**; diffing case names against the old trees yields exactly **one addition, `async_download`** (it registers under `FENESTRA_ENABLE_UPDATER=ON`, so the off and BACK-only tiers stay at 88 and 99). The old numbers stay on this page as an **archive**; quote the head-face figures from this line. **Reverse anchor** = any `add_test` change moves all five figures, so re-run `ctest -N` before citing instead of reusing the historical values here.

### 1.1 Cross-platform unit/contract tests (`add_test` first appears at root `CMakeLists.txt:166`, last at :1933; the range shifts with every source-list insertion, so locate by case name before citing)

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
| updater (gated, not registered by default) | v2 = 24 cases from `updater/tests/` (new `add_test` calls measured at `CMakeLists.txt:428-578`, block :381-581) plus the `release_chain_v2` contract (:612, block :601-620, which additionally needs `fns-sign` and python3 - without python3, :602-606 only warns); archive = 11 `*_back` cases (:253-374, `relaunch_win_back` Windows-only) plus `e2e_update_back` → see [08 §6/§7/§10](08-updater.md) (re-measured 2026-12-07 after WP-11) |

### 1.2 Platform-specific tests

- **Cocoa `.mm`** (`CMakeLists.txt:1439-1470`): `cocoa_quit_guard_test`, `cocoa_quit_threading_test`, `cocoa_window_lifetime_test`, `hotkey_cocoa_tap_test`.
- **Linux/GTK/Xvfb** (:1409-1437): `gtk_window_lifetime_test`, `gtk_platform_lifetime_test`, `linux_session_removed_test` (`SKIP_RETURN_CODE 77` + `TIMEOUT 60`).
- **Win32** (:1472-1508): `win32_close_guard_test`, `win32_quit_threading_test`, `win32_window_lifetime_test`, `win32_file_drop_test`, `win32_file_drop_integration_test`.

Precedent reminder: files isolated by `#if _WIN32` **do not compile** on a mac laptop — local green ≠ the platform compiles; run include-order/syntax self-checks before pushing (backstopped by CONTRIBUTING and the CI matrix).

### 1.3 CLI script-driven tests (`cmake -P`)

`scripts/test_cli_{templates,gen,build_errors,package_resources,release,release_exec,package}.cmake`, registered by `CMakeLists.txt:1245-1301` (shaped like `cmake -DCLI=… -DOUT=… -P scripts/test_cli_*.cmake`; `cli_release_exec` additionally requires the `fns-sign` target, :1286-1294). `cli_release_exec` simulates the release chain with `.cmd`/PowerShell stubs (the Windows-port precedent: stubs must invoke the same tools at the same wording as the product).

### 1.4 e2e smoke (examples/ dual role: minimal runnable + acceptance)

`fns_add_e2e_test()` (`CMakeLists.txt:1647-1663`): env `FNS_STRICT_CSP=1`; on Linux adds `WEBKIT_DISABLE_COMPOSITING_MODE=1`, `WEBKIT_DISABLE_DMABUF_RENDERER=1`; `LABELS "e2e;gui"`, `TIMEOUT 120`; **on Windows wrapped by the `e2e_guard` launcher + `SKIP_RETURN_CODE 77`** (no interactive desktop goes gray, not red — see [06 §8](06-cli.md)). Cross-platform registration range :1665-1745; the Windows-only sample/acceptance range :1748-1804 (`hello_window`, `system_smoke`, `leak_probe`, `fenestra_acceptance`):

`webview_smoke` (WebView2 loading), `ipc_smoke` (JS invoke→C++ round trip), `generated_smoke` (generated command→registry→IPC), `asset_smoke` (app:// directory assets + sub-script), `directory_smoke` (directory URL falls back to index.html, plus `concurrent_main.cpp`), `not_found_smoke` (404.html fallback), `multi_window_smoke` (two windows, independent IPC bridges), `async_ipc_smoke` (Worker+AbortSignal+timeout), `session_end_smoke`, `update_smoke` (**the v1-archive sample**: links `fns_updater_back`, :1597-1599, compiled only with `FENESTRA_ENABLE_UPDATER_BACK=ON` and registered as `e2e_update_back`, :1689-1691; v2 has no smoke sample — only `updater/tests/` unit cases plus the `release_chain_v2` contract, see [08 §6/§7](08-updater.md)), `system_smoke`, `hello_window`, `leak_probe` (handle-leak diagnostic payload), `system_showcase` (comprehensive demo, with a visible frameless panel for screenshot evidence).

### 1.5 Leaks and acceptance

- `e2e_webview_leak` (:1793-1796), `e2e_cmd_plane_leak` (:1800-1803) — both inside the `if(WIN32)` range (:1748-1804); the latter is the regression criterion for the winhttp handle-leak root fix (fix in [04 §6](04-platform-layer.md) SharedSession).
- Windows real-desktop acceptance harness: `scripts/acceptance_windows.ps1` (single instance/deeplink, crash recovery, UIA, async IPC; `e2e_acceptance_windows` is gated by `FENESTRA_ENABLE_ACCEPTANCE_TESTS` (default ON), :1779-1790, `TIMEOUT 240` + `SKIP_RETURN_CODE 77`; probe `examples/acceptance/uia_probe_win32.cpp`; report `docs/acceptance-windows-report.md`).

### 1.6 fuzz (`tests/fuzz/`)

- Shared fixture `tests/fuzz/fuzz_harness.{h,cpp}` (134 lines; the four check functions at :24-106, `run_once` at :110-132): frame decoding `check_frame_decode`, the Base64 canonicalize-and-reencode round trip `check_text_channel`, `check_cmdgen_parse`, and the #12 WP-A addition `check_content_range` (:83-106, the resume-decision surface); criterion: **"no input may crash or trigger UB"**. The fixture does not link `fns_http` — Content-Range parsing is compiled in directly so the fuzz target stays free of platform transports (`CMakeLists.txt:153-154`).
- Two entry points: `fuzz_libfuzzer_main.cpp` (`fns_frame_fuzz`, `-fsanitize=fuzzer,address`, :188-196) and `fuzz_replay_main.cpp` (`fns_frame_fuzz_replay`, the seed-regression surface, :155-161, runs with the regular test suite on all three platforms).
- **32** seeds in `tests/fuzz/seeds/` (measured): `frame_*` 11 (bad length/bad magic/truncation/trailing bytes/declared overrun), `b64_*` 8 (padding/character set/non-canonical/empty), `cmdgen_*` 6 (NUL/unclosed string/nested templates/unclosed attribute/line splicing), `range_*` 7 (valid/all-star/reversed/leading zero/overflow/junk).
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
| `check_docs_i18n_parity.py` | zh/en doc pairs: include sequences equal entry by entry, both sides ban inline code blocks (code single-sourced in `docs/_shared/snippets/`), include targets must exist, H2 counts/anchor sets equal, no CJK characters in the English page |
| `gen_sbom.py` | deterministic SBOM (vendored dependencies + licenses) |
| `bench_history.py` / `test_bench_history.py` | benchmark history criterion / contract test of the criterion itself |
| `gen_release_manifest.py` | release manifest payload + optional fns-sign envelope (the v2 single `manifest-feed.json`, schema 2 / format `fns-v2`) |
| `test_release_chain_v2.cmake` | v2 release-chain↔client contract script: the real script produces the manifest, the real `fns-sign` signs the envelope, the real v2 client reads it plus four must-reject shapes (registered as `release_chain_v2` by `CMakeLists.txt:601-620`) |
| `sign_macos.sh` / `notarize_macos.sh` / `sign_windows.ps1` / `test_windows_signing.ps1` | signing/notarization chain / self-signed round-trip self-test |
| `package_appimage.sh` | AppImage via linuxdeploy (`--stage-only` for CI validation) |
| `acceptance_windows.ps1` | Windows real-desktop acceptance |
| `test_cli_*.cmake` | CLI behavior assertions (registered into CTest) |

## 4. Documentation and comment conventions

- User docs live in `docs/` (mkdocs site; zh/en pairs pass via snippet single-sourcing); `docs/evidence/` archives dated real-machine evidence (originals must never be transcoded/overwritten).
- Code comment discipline (induced from existing code): write only the "why" — destruction order, thread constraints, degradation reasons, precedent numbers (dogfood #N / issue #N) all live in comments; new first-party files stay <= 500 lines.
- Pre-commit self-check list in `CONTRIBUTING.md`; changes to generated artifacts must come with `--check` double-green (`examples/commands.h`→`generated/`, `examples/demo_commands.h`→`generated/demo/`).
