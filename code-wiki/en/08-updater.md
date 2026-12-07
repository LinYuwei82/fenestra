# 08 Auto-Updater (updater-back/, archived v1)

> **Archived v1 (2026-12-07, WP-1 rename)**: `fns_updater` is being rebuilt from scratch against electron-updater, and the original names `FENESTRA_ENABLE_UPDATER` / `fns_updater` / `fns::updater` now belong to the new module (`docs/updater-v2-rebuild-plan.md`). Everything on this page is the archive: gate `FENESTRA_ENABLE_UPDATER_BACK`, namespace `fns::updater_back`, and all 12 archived ctest names carry a `_back` suffix.

> Optional module: **not built by default**; `-DFENESTRA_ENABLE_UPDATER_BACK=ON` (`CMakeLists.txt:236`) produces the static library `fns_updater_back` (:238-261, links `fns_crypto` + `fns_http`, plus the `version` lib on Windows). Layout: `updater-back/include/fns/updater_back/*.h` + `updater-back/src/*.cpp` + `updater-back/tests/`; the vendored TweetNaCl was neutralised into `crypto/third_party/tweetnacl/` (`fns-sign` has its own gate at :364). Design docs: `docs/updater-win-apply.md`, `docs/catchup-release-chain.md`.

## 1. Design invariants

1. **Verify signature first, then parse, then validate, then write atomically** — hash/size checks are deliberately not exposed as public APIs, only as internal steps orchestrated by `check_now/download_now/download_async/apply_update` (`updater.h` comments + `README.zh-cn.md`, the Chinese manual).
2. **The profile never sees unverified bytes** (hard ordering convention in `manifest.h`).
3. No external crypto/network dependencies: Ed25519 uses vendored **TweetNaCl** (public domain, `fns_crypto` target, `CMakeLists.txt:59-64`); networking goes through system APIs (WinHTTP / NSURLSession / libcurl, degrading to `UnsupportedPlatform` when absent, see [04 §6](04-platform-layer.md)).
4. **Manual triggering only**: just `check_now()`, no background polling.

## 2. Configuration and main class (`include/fns/updater_back/updater.h:22-104`)

- `UpdateConfig{manifest_url, public_key_hex, current_version, state_file, channel, keyring, profile, state_store}` (the last three appended for aggregate-initialization compatibility).
- `Updater{check_now, download_now, download_async}`.
- `DownloadOptions{max_attempts=1, on_progress, on_complete}`; `AsyncDownload{stop_source, future}` + `cancel/valid/wait` — retries target only `Network/HttpStatus`; cancellation returns `Cancelled` leaving no half-file; `size=0` skips the size criterion but SHA-256 must still match; when the total size is known, the final progress callback appears only after hash verification and a successful write (prevents "100% but failed").

## 3. Manifest and verification

### 3.1 Envelope and manifest (`manifest.h:17-86`, implemented `src/manifest.cpp`)

- Outer `SignedEnvelope{payload_b64, signature_b64, key_id?}`: Ed25519-verify the **raw bytes** of the payload before parsing it, preventing tampered fields from taking effect (`parse_envelope` :55).
- payload v1 fields: `schema(=1) / version / release_seq / url / sha256 / size(optional=0) / notes / channel(stable|beta)`; `UpdateInfo{version, release_seq, url, sha256_hex, size, notes, channel}`.
- `ManifestProfile{supports(schema,product), parse(payload_json)}`: an injected v2 profile still reuses the same Keyring verification; without injection the built-in `make_schema_v1_profile` (`SchemaV1Profile`, `manifest.cpp:205`) applies; profile declines → fall back to built-in v1 → still declines → `UnsupportedSchema`.

### 3.2 Keyring multi-key (`keyring.h:17-55` + `src/keyring.cpp`)

`KeyPurpose{Manifest, Appcast}`, `SigningKey{key_id, purpose, public_key_hex}`, `Keyring::add/empty/size/select/verify` (multiple matches → `KeyAmbiguous`, none → `KeyNotFound`); a non-empty `cfg.keyring` takes priority over `public_key_hex`; free function `verify_envelope(ring, purpose, envelope)` supports appcast-standalone verification.

### 3.3 Channel / anti-downgrade / anti-replay

- `channel.h:9-28`: `ReleaseChannel{Stable=0,Beta=1}` + `channel_accepts` — subscribing to stable rejects beta (`ChannelNotAllowed`); subscribing to beta accepts both (friendly to staged-rollout fallback).
- `state.h:17-61` + `src/state.cpp`: `ReleaseState{last_seq,last_version}`, `ReleaseCursor{seq,version}`, `ReleaseStateStore{last_seen_seq,commit_seq}` (custom store injectable to isolate multiple products/channels), `make_file_release_state_store` (default single-record file format, `FileReleaseStateStore` :135), `write_file_atomic`.
- Dedup semantics stay in `Updater`: `release_seq` regression → `ReplayDetected`; same sequence + different version → reject (same seq without version evidence → `CursorVersionMissing`); manifest version below current → `DowngradeRejected`; **commit only when seq advances** (`src/updater.cpp:213-323` check_now six-step flow: fetch envelope → parse → decode → verify → identity/profile → channel → replay/downgrade/cursor → commit).
- `error.h:9-106`: 24-value `UpdateError` enum + `to_string` + `error_detail`.

## 4. Download (`src/updater.cpp`)

Synchronous `download_and_write` (:47-85: size criterion + sha256 comparison + atomic write); asynchronous `stream_download_to_file` (:90+: `.tmp` + `Sha256Stream` streaming hash, progress deferred until verification passes); `download_now` (:325) / `download_async` (:338). Download semantics are consistent across the three platforms: follows redirects by default (≤20 hops), 15s connect timeout, 30s overall (reuses `fns_http`, `http.h:18-64` aliases to the kernel's `HttpResponse/HttpChunkSink`).

## 5. Apply and relaunch (`apply.h:17-91` + `src/apply*.cpp`)

- `ApplyStrategy{pre_apply, apply}`: `pre_apply` performs a cancellable confirm/save before the swap, returning false → `Cancelled`.
- Built-in strategies:
  - `make_nsis_strategy(NsisOptions)` (`NsisStrategy`, `apply.cpp:264`): silently runs `<package> /S`; post-install verification reads the HKCU registry `InstallLocation/DisplayVersion` — **the keys written by `packaging/fenestra.nsi` are the contract** (nsi :23-24, 35-44); `NsisOptions{silent_args, installed_path, installed_exe, expected_version, wait_timeout, runner, version_probe}`.
  - `make_green_tree_strategy(install_root)` (:252): whole-tree replacement in a portable directory (`.old/.new`, `replace_tree` :126).
  - `make_app_bundle_strategy()` (macOS .app zip, ditto unpacking preserves signed resources, directory swap :178/:306).
  - `make_appimage_strategy()` (Linux in-place replacement: the `APPIMAGE` environment variable locates itself, copies to `<name>.new` then renames to swap, the old file stays as `<name>.old` :85/:327; PE/AppImage detection in `src/pe_detect.cpp`).
  - DEB/RPM explicitly go through system package managers; the framework does not own them.
- `apply_update(path, strategy)` (:361); the **single-argument overload is `[[deprecated]]`** (:374) — any production call is
  blocked at compile time by `-Wdeprecated-declarations` + `-Werror` (the former `check_deprecated_apply.py` static gate
  was removed with the v2 rebuild, see rebuild plan §11.2 A).
- `relaunch(executable, argv)` (:406): POSIX `execv` replaces the process / Windows `CreateProcessW` + `ExitProcess(0)`; **success never returns, returning means failure**; requires calling `Runtime::release_single_instance()` beforehand (§13.1 wording; POSIX releases naturally via FD_CLOEXEC but the unified rule is to release first); the single-argument overload is likewise deprecated (:450).

## 6. Tests

`updater-back/tests/`: main suite `updater_test.cpp` + `updater_test_support/{codec,check,download,profile,state}.cpp`; `apply_test.cpp`, `pe_detect_test.cpp`, `nsis_verify_test.cpp`, `relaunch_win_test.cpp`; HTTP surface `http_test.cpp`/`http_body_test.cpp`/`http_stream_test.cpp` (with the `local_http_server.{h,cpp}` loopback server); `sign_test.cpp`, `channel_test.cpp`, `keyring_test.cpp`. Registered at `CMakeLists.txt:272-352`. End-to-end sample `examples/update_smoke/` (page-triggered check → download verification). Real-machine evidence: `docs/evidence/updater-win-apply-20261204`, `relaunch-20261204`.
