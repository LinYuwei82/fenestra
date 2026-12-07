# 08 Auto-Updater (updater/, v2)

> **v2 rebuild (2026-12-07 · this page rewritten in WP-7)**: `fns_updater` was rebuilt from scratch following the *shape* of electron-updater (the trust root was not moved by one notch). First-round scope = manifest feed + event stream + auto-download/pending-install + multi-artifact; no block-level delta, no provider ecosystem. Plan and per-stage acceptance: `docs/updater-v2-rebuild-plan.md`. The original module is archived wholesale as `updater-back/` (gate `FENESTRA_ENABLE_UPDATER_BACK`, default OFF, see §7).

> Optional module: **not built by default**; `-DFENESTRA_ENABLE_UPDATER=ON` (`CMakeLists.txt:378`) produces the static library `fns_updater` (sources :381-401, include dir :403, links `fns_crypto` + `fns_http` :404, plus the `version` lib on Windows). Layout: `updater/include/fns/updater/*.h` + `updater/src/*.cpp` + `updater/tests/`; `fns-sign` has an independent gate at :544 (**hard-requires** `fns_updater`). Ed25519 still uses vendored TweetNaCl (`crypto/third_party/tweetnacl/`, `fns_crypto` target).

## 1. Design invariants

1. **The trust-root order is hard** (`updater/include/fns/updater/updater.h:19-21`): fetch feed → decode envelope → **Ed25519-verify the raw payload bytes** → read identity → profile parse → channel → cursor verdict → advance the cursor only when allowed. hash/size checks are not public APIs, only internal orchestration steps.
2. **The profile never sees unverified bytes**; verification precedes any field taking effect.
3. **Feed origin is decoupled from the trust root**: `FeedSource` (`feed.h:15-27`) only returns text, so HTTP and injected static text run the same code path; the "an injected envelope must be rejected" case therefore runs the production path.
4. No external crypto/network dependencies: networking reuses the kernel's `fns_http` (WinHTTP / NSURLSession / libcurl, degrading to `UnsupportedPlatform` when absent, see [04 §6](04-platform-layer.md)).
5. **A verification or digest mismatch never leaves a partial file**; every write goes through `.tmp` plus an atomic rename.

## 2. Manifest contract (single feed, new lineage)

- One `manifest-feed.json` carries **all platforms and all artifacts** (switched in WP-6; the old per-platform two-file layout is void).
- Outer `SignedEnvelope{payload(b64), signature(b64), key_id?}` → `DecodedEnvelope{payload_json, signature, key_id}`.
- Identity test (`manifest.h`): `schema == 2` **and** `format == "fns-v2"`; a missing `product` means a generic feed, while a client-side `UpdaterOptions::product` only narrows. Any mismatch → `UnsupportedSchema` — **the v1 lineage (schema=1) is explicitly rejected by the new module**.
- Payload fields: `version` (required, exactly three segments), `release_seq` (required, `0` forbidden = local unreleased sentinel), `channel?` (absent = `stable`; when present only the two literals `stable` / `beta` are accepted, anything else = `InvalidManifest`, `channel.cpp:5-13`), `releaseNotes?` (optional, stored in `UpdateInfo::notes`; **there is no `notes` alias** — the generator writes `releaseNotes` too, `scripts/gen_release_manifest.py:308`), `files[]` (required, non-empty).
- `Artifact{url, digest_b64, size, platform, arch}`: `sha512` (base64) is **required** and must decode to **exactly 64 bytes** (not hex); `size` optional; an absent `platform` = generic fallback.
- `select_artifact` (`manifest.cpp:213-232`): with multiple artifacts for one platform the **first match wins**, and entries without a platform tag are used only if no platform matches at all — so `files[]` order is a contract (installer before archive, see `INSTALLER_SUFFIXES` in `scripts/gen_release_manifest.py`).
- `UpdateInfo{version, release_seq, channel, notes, artifacts}`.
- Keys: `Keyring` (validated at registration, **no empty-keyring single-key fallback**), `KeyPurpose{Manifest, Appcast}`, `SigningKey{key_id, purpose, public_key_hex}`.

## 3. Layering and public API

- **Primitives** (stateless, unit-testable): `error.h` (24 values incl. `None` + `to_string` + `error_detail` for 4 codes), `version.h` (exactly three segments, no trimming, no `v` prefix), `channel.h`, `manifest.{h,cpp}`, `keyring.{h,cpp}`, `state.{h,cpp}`, `http.{h,cpp}`, `feed.{h,cpp}`, `download.{h,cpp}`, `apply*.{h,cpp}`.
- **Orchestration**: `AutoUpdater` (`updater.h:22-54`) = `check_for_updates()` → `std::expected<std::optional<UpdateInfo>, UpdateError>`, `download_update(info, platform?, arch?, on_progress?, stop_token?)`, `downloader()`; the constructor accepts injected `HttpClient` / `ReleaseStateStore` / `ManifestProfile` / `FeedSource`.
- **Scheduling**: `UpdaterService` + `ServiceOptions` (`service.h:29-121`).
- **Event stream** (`events.h:16-107`): 8 kinds (`checking` / `up-to-date` / `available` / `download-progress` / `downloaded` / `applying` / `applied` / `error`), `UpdateEvent{kind, info, received, total, error, package}`, `UpdateEventBus` and RAII `Subscription` — emission happens outside the lock, unsubscribe is idempotent, subscriber exceptions propagate.
- Namespaces stay isolated from the v1 archive: v2 uses `fns::updater`, v1 uses `fns::updater_back`.

## 4. Download, resume and cursor semantics

- `UpdateDownloader` (`download.h:35-55`) yields `DownloadResult{path, bytes, digest}`; `partial_path()` marks the resumable intermediate state; when the total size is known the **terminal progress event only appears after both the digest and the write succeed** (prevents "100% but failed").
- Default retries `kMaxAttempts = 2` (`download.cpp:23`), targeting only `Network/HttpStatus` errors; cancellation returns `Cancelled` and leaves no half-file.
- **All four resume triggers fall back to a full re-download** (WP-4 ruling B): server without Range support / local `.part` digest mismatch / remote size changed / invalid already-downloaded byte count. Landing points are tabulated in rebuild plan §14.
- The cursor is keyed by the **`product + format + channel`** triple (`state.h:20-70`, new v2 format): `ReleaseCursor{seq, version}`, `ReplayVerdict{Accept, AlreadySeen, Rejected}`, `judge_release(...)`, `CursorVersionMissing`, `write_file_atomic`.
- HTTP surface: `StreamRequest` + `on_head` (once per hop; the last call corresponds to the response whose body is actually delivered, `http.h:45-49`) and **a 2xx delivery gate** (2xx includes 206; non-2xx delivers zero chunks and returns `HttpStatus`, and network errors pass through unchanged instead of being rewritten into status errors). The redirect cap of 20 hops is set by this module (`http_system.cpp:14`). **v2 sets no timeouts of its own**: without an explicit `timeout_ms` the effective values are the underlying `fns_http` defaults (WinHTTP resolve/connect/send 15s + receive 30s, `src/platform/http/http_winhttp.cpp:264-266`; curl 30s, `http_curl.cpp:195`; NSURLSession 30s per request + 15s more for the resource, `http_apple.mm:225-230`).

## 5. Three install policies and the pending-install marker

- `InstallPolicy` (`config.h:16-20`, `UpdaterOptions::install_policy` defaults to **`DeferredAtStartup`**):
  1. `DeferredAtStartup` — quitting only writes a pending marker; the next startup installs then relaunches. **Consistently promiseable on all three platforms.**
  2. `ImmediateOnQuit` — applies at quit time, falling back to "install on next startup" when it fails; applies to Windows/macOS.
  3. `RelaunchNow` — swaps and restarts immediately after download; only Windows can be promised, **non-Windows returns `ApplyUnsupported`** (never a silent no-op).
- Pending marker (`install.h:21-55`): `PendingInstall{package, version, sha512_b64}`, `pending_install_path`, write/read/clear, `verify_package_digest`, `DeferredInstallOutcome{installed, path}`; the **hard order** of `install_pending_at_startup(dir, strategy, relaunch_exe?, relaunch_argv?)` = read marker → recompute digest → `pre_apply`/`apply` → clear the marker only on success.
- Four built-in strategies (`apply.h:20-81`): silent NSIS install with post-install version read-back, whole-tree replacement for portable directories, macOS `.app` directory swap (`ditto` preserves signed resources), Linux in-place AppImage replacement. **There is no default-dispatch overload** = the caller must pick a strategy explicitly (ruling A). `NsisOptions{silent_args="/S", installed_path, installed_exe, expected_version, wait_timeout, runner, version_probe}`.
- `pre_apply` performs the cancellable confirm/save before the swap; returning false → `Cancelled`. DEB/RPM explicitly go through system package managers; the framework does not own them.
- Internals are split across `apply_detail.h` / `apply.cpp` / `apply_win.cpp` / `apply_verify.cpp` (scenarios M-A…M-E): PE detection = MZ + `PE\0` + Machine ∈ {I386, AMD64, ARM64}; the default version read-back uses the three-segment FileVersion from `VS_VERSION_INFO`.
- `relaunch(exe, argv)`: POSIX `execv` replaces the process / Windows `CreateProcessW` + `ExitProcess(0)`; **success never returns, returning means failure** (`updater/src/apply.cpp:374`, execv at :404, CreateProcessW/ExitProcess at :385/:392); call `Runtime::release_single_instance()` first (the kernel contract text lives at `include/fns/kernel/runtime.h:135-139`).

## 6. Scheduler and release chain

- `UpdaterService`: `poll_interval == 0 ⇒ start() returns false` (default OFF); `tick()` / `check_in_flight()` single-flight / `start()` / `stop()` / `next_delay(round)` / `consecutive_failures()` / `reset_failures()`; backoff `retry_backoff_base=60s` → `max_backoff=3600s` with `jitter_seed` and `suppress_repeat_errors`; with no strategy configured, `quit_and_install` reports `ApplyUnsupported`.
- Q2 defaults: `auto_download=false`, `poll_interval=0` — **flipping a default requires its own later commit, after real-machine acceptance.**
- Release chain (WP-6): `scripts/gen_release_manifest.py` emits the v2 lineage only (single payload/feed file pair, `--assets/--out-dir/--version/--release-seq/--channel/--base-url/--notes/--product/--key-id/--signer/--from-latest-yml`, `INSTALLER_SUFFIXES` ordering, UTF-8 stdout reconfigured for the cp1252 codepage, `[notice]` lines on stderr outside orchestration mode); the cursor is written by `ReleaseStateStore::commit(key, cursor)` (`state.h:49-61`, keyed by `CursorKey{product, format, channel}`) — **the method is not v1's `commit_seq`** (commit `70f506a` restored the real name in the diagnostic string); the Linux AppImage strategy locates itself through the `APPIMAGE` environment variable and swaps in place (`apply.cpp:327-359`), returning `ApplyUnsupported` when the variable is unset — the manifest neither supplies nor does the module build an AppImage file name.
- CI coverage (anchors read from the files): `ci.yml` **has no `workflow_dispatch` trigger** (push `main` + `pull_request` only, `ci.yml:6-9`). The only routine tree that opens v2 + archive + signing together is the windows `build-pack` step (`ci.yml:41-48`, flags at `:46`); the unix matrix opens v2 + SIGN only (`ci.yml:125-133`); the three release-chain platform jobs each open all three gates (`release.yml:139`/`:252`/`:333`); `build-sign` opens v2 + SIGN only (`release.yml:481-482`).
- The v1 archive's three-platform full run lives in its own workflow, `updater-back-nightly.yml` (cron `23 4 * * *` plus a `build_config` dispatch, matrix ubuntu-24.04 / macos-latest / windows-2022, opening `-DFENESTRA_ENABLE_UPDATER_BACK=ON` only, `:46-50`), guarded by a "the suite really ran" assertion that greps `updater_back` / `keyring_back` (`:74-82`).
- Manifest generation and signature verification happen only in the `publish` job (ubuntu-24.04, `release.yml:363/374`, script call at `:495`) — **there is no CI step that generates a v2 manifest on Windows**. The Windows side of the release chain is covered by the local `release_chain_v2` case (`CMakeLists.txt:565-578`, which is not registered when python3/python is missing; `:563` warns explicitly) plus the windows `build-pack` compile/ctest surface; real machines remain unverified.

## 7. Archived v1 (`updater-back/`) and real-machine evidence

- The archive is a wholesale rename: source tree and every test case kept **as-is** — `updater-back/include/fns/updater_back/*.h` + `updater-back/src/*.cpp` + `updater-back/tests/`, namespace `fns::updater_back`. Names carrying `_back` in ctest: **11 on macOS/Linux, 12 on Windows** — `updater_back` / `apply_back` / `pe_detect_back` / `nsis_verify_back` / `http_back` / `http_body_back` / `http_stream_back` / `sign_back` / `channel_back` / `keyring_back` plus the end-to-end `e2e_update_back` (`CMakeLists.txt:1689-1691`, registered whenever the archive gate is on), with Windows additionally registering `relaunch_win_back` (`:314-318`).
- Rollback posture: turn `FENESTRA_ENABLE_UPDATER` off and `FENESTRA_ENABLE_UPDATER_BACK` on (rebuild plan §11.1 item 4; both targets compile during the buffer window).
- v1 contract, for rollback reference only: `UpdateConfig{manifest_url, public_key_hex, current_version, state_file, channel, keyring, profile, state_store}`, `Updater{check_now, download_now, download_async}` (manual triggering only, no background polling), payload `schema=1` with a single artifact (`url` + hex `sha256`), `apply_update(path, strategy)` plus the **deprecated** single-argument overload, and `examples/update_smoke/` still linking `fns_updater_back`.
- Real-machine evidence (from the v1 era, still valid): `docs/evidence/updater-win-apply-20261204`, `relaunch-20261204`. **Every v2 capability starts its account as "unverified"** and is only upgraded per platform after real-machine runs (see the stage accounts in rebuild plan §12–§18).

## 8. Erratum (2026-12-07)

1. The previous version of this page (§5) claimed that post-install verification reads the HKCU registry keys `InstallLocation/DisplayVersion`, making `packaging/fenestra.nsi` the contract. **That is false**: NSIS verification in both v1 and v2 goes through `version_probe` (default: FileVersion from `VS_VERSION_INFO`) reading the installed executable, and `updater-back/src/apply_verify.cpp` / `apply_win.cpp` contain zero registry accesses; the lines at `packaging/fenestra.nsi:24,40-42` are **uninstall metadata written by the installer itself**, never read by the updater.

2. The v2 `CursorVersionMissing` diagnostic string used to say "write it at `commit_seq` time" — `commit_seq` is the **v1 archive** method (`updater-back/include/fns/updater_back/state.h:53`), while v2 exposes `ReleaseStateStore::commit` (`state.h:58-60`). Corrected by commit `70f506a`.
