# Fenestra Capability Matrix (historical evidence snapshot, 2026-12-03)

[Chinese version](../capability-matrix.md) — the source of truth.

--8<-- "_shared/snippets/capability-matrix/source-of-truth.txt"

> **Snapshot declaration (re-checked 2026-12-03)**: the original investigation covered
> `fenestra@9d88cb5` and the commits/worktrees of three external applications at that time. It
> records the usage and verification state **as of that point in time**; it is not a live
> capability list, and its "uncommitted" / "untracked" judgments must not be used to infer the
> current Fenestra trunk. The original evidence and line numbers below are kept; they do not
> mean those external applications still have the same state. For the current framework API,
> see [api.md](../api.md) and the source code.
>
> **Fenestra-side follow-ups**: the about page and `fs.stat` / `fs.write_atomic`, marked
> "worktree only" at investigation time, have since landed in `main`: about base capability in
> commit `85e0838`, the four-layer extension in `e7089a7`, and `fs.stat` / `fs.write_atomic` in
> `95ca0c1`. Read those entries as "on the framework trunk, but with no application call or
> real-machine acceptance evidence at investigation time" — that does not mean external
> applications have wired them up or passed real-machine verification.
>
> **WP5 (issue #7) follow-up**: the framework added per-file temporary dialog grants
> (`FsTemporaryScope` in `fns/kernel/fs_scope.h`, registration via
> `Runtime::fs_temporary_scope()`, consumption via `FsOptions::temporary_scope`) and declarative
> `[permissions]` wiring (`apply_permission_options`, capability-name validation with line
> numbers at parse time). Verb-level capabilities (`fs.read` / `fs.write` / `fs.write_atomic` /
> `fs.stat` / `fs.list` as separate names) exist since the command set landed; this closed the
> configuration-side loop. See the corresponding [api.md](../api.md) sections; application-side
> wiring follows each application repository's commits — this snapshot table is not backfilled.
>
> **#19 (2026-12-04) follow-up**: the framework write-side guard and read-side baseline landed
> in `main` (commit `19976c6`, design `docs/fs-write-guard.md`): `fs.read` returns `mtime`;
> `fs.write` / `fs.write_atomic` support the `if_exists` / `expect_mtime` / `expect_size` guard
> fields, conflicts return the dedicated error code `conflict`; behaviour without guard fields
> is unchanged. The row "fs.write_atomic has no application use and no real-machine
> verification" below keeps the original snapshot wording; mdpad wiring and real-machine
> acceptance are backfilled separately under #19 WP3.
>
> **#9 (2026-12-05) follow-up**: the three-platform real-machine records for command-plane
> WP1–WP4 landed in §3.16/§3.17 — macOS + Debian13 full real-machine runs green, Win200 relay
> judgement group green; both reds were on the test/tool side and were root-fixed (`leak_probe
> cmds` payload template literal segment, `72fafd3`; `fns build` resource packaging UTF-8 →
> wide-char path, `601ef4d`). On Windows the fix is settled only by the CI windows job
> regression — do not cite it as "Windows fully green" before that settles.
>
> Original scope: framework capabilities in `/Users/lin/Projects/fenestra`, checked against the
> three real applications `xiaotu-inventory`, `mdpad`, `mote`.
>
> This document answers two questions only: **at the time of the original investigation, was
> this application actually using this Fenestra capability**, and **where is the evidence**.
> Cells without found evidence say `未验证` (unverified) or `未能确认` (unconfirmable); nothing
> is filled in by inference.

## 0. Conclusion-first facts

| Repository | Original HEAD | Original worktree state (historical record, not current) |
| --- | --- | --- |
| `fenestra` | `973bc80` | All capabilities discussed here were committed; unrelated parallel uncommitted changes existed at check time and are excluded from conclusions |
| `mdpad` | `b484a65` | Uncommitted changes: framework `about` integration (main program, frontend, index page) |
| `mote` | `8bdb7e7` | Uncommitted changes: the `fns_updater` bridge for the Fenestra shell (5 untracked files + 7 `M` files, incl. `modules/update-fenestra/`, `native/tests/update_fenestra_tests.cpp`) |
| `xiaotu-inventory` | `82fa078` | Clean |

> Note: the table below separates "commit evidence" from "worktree evidence at writing time".
> Worktrees may have been modified concurrently while writing; any conclusion labelled
> "worktree" must not be read as committed fact.

**The most important prerequisite fact: `xiaotu-inventory` is not a Fenestra application.**
`grep -ri "fenestra"` over the whole repository (excluding `.git`) returns 0 hits; the root
`CMakeLists.txt` has no `FENESTRA_ROOT` / `add_subdirectory`; its desktop shell is a self-built
WebView2 / WKWebView shell (`shell/win/main.cpp`, `shell/mac/webview.mm`). Therefore every
framework-capability cell for xiaotu below says "not used" — that is not "used but unverified",
it simply does not consume this framework. Its same-named self-built implementations are part
of the "duplicate implementations" conclusion later in this document.

`mote` also needs a two-layer distinction:

- **Default shipping shell**: `shell/win/` (Win32 + WebView2) and `shell/mac/` (AppKit +
  WKWebView). `MOTE_FENESTRA_SHELL` in `native/CMakeLists.txt:20` defaults to `OFF`; the
  overview diagram in `docs/技术方案.md` lists only these two shells.
- **Fenestra shell**: `shell/fenestra_win/`, `shell/fenestra_mac/`, optional Step 1/2 targets
  with their own packaging scripts (`tools/package/package_fenestra_macos.sh`, and the
  `MoteFenestraWin.exe` path of `tools/package/package_windows.ps1`). Only this layer can ever
  count as "using Fenestra"; this document labels it "Fenestra shell only".

## 1. Status vocabulary

- **In use** (`在用`): application code really calls the framework API, and the wiring can be
  found in a commit or a runnable artifact.
- **Partial** (`部分用`): only a subset is used, or it exists only in an optional shell / an
  uncommitted worktree.
- **Not used** (`未用`): no framework API call found in the whole repository, or the
  application is not a Fenestra application.
- **Unverified** (`未验证`): an implementation/wiring exists, but no real-machine acceptance
  record was found (unit tests and e2e tests do not count as real-machine acceptance).
- **Unconfirmable** (`未能确认`): evidence in the repositories is insufficient to confirm
  either usage or non-usage.

Only three kinds of artifact count as real-machine acceptance evidence: real-machine
acceptance reports/checklists, real-machine measurements explicitly written into commit
messages, and dated acceptance paragraphs with results in application documentation.

## 2. Overview matrix

Rows correspond 1:1 to §2 of the [Chinese source of truth](../capability-matrix.md); statuses
use the vocabulary of §1 above.

| Framework capability | `xiaotu-inventory` | `mdpad` | `mote` |
| --- | --- | --- | --- |
| File dialog | Not used (not a Fenestra app) | **In use** | Not used (its Fenestra shell is self-built too) |
| fs read/write & atomic write / `fs.stat` | Not used (not a Fenestra app) | **Partial** (`read`/`write` in use; `stat`/`write_atomic` not used; `list` is called but not granted) | Not used (self-built `EditorController`) |
| Single-instance lock & argv forwarding | Not used (not a Fenestra app) | **In use** | **Partial** (Fenestra Windows shell only; the macOS shell is not configured) |
| Drag & drop | Not used | Not used | **Partial** (Fenestra shell only) |
| Tray | Not used | Not used | Not used |
| Multi-window | Not used | Not used | **Partial** (Fenestra shell only) |
| Update (manifest / signature verify / download / apply) | Not used (not a Fenestra app) | **In use** (macOS end-to-end) | **Partial** (Fenestra shell only, and only in the uncommitted worktree; the default shipping shell is self-built) |
| About page | Not used (not a Fenestra app) | **Partial** (uncommitted worktree only) | Not used (self-built) |
| Diagnostics & logging | Not used (not a Fenestra app) | **In use** (logging + crash; diagnostic events not consumed) | **Partial** (crash config only; logging self-built) |
| Menu & command table | Not used (not a Fenestra app) | **Partial** (command table in use; menu not actively used) | **Partial** (menu in use; command table self-built) |
| Deep links / file association | Not used | **Partial** (file association / file open; deep links not used) | **Partial** (macOS file open; Windows association self-built) |
| Global hotkeys | Not used | Not used (framework side newly landed in #8 WP1; app wiring not started) | Not used |
| Autostart | Not used | Not used (framework side newly landed in #8 WP2; app wiring not started) | Not used |

## 3. Per-capability evidence

The full file/line-level narratives below live in the sections referenced by each entry — the
[Chinese source of truth](../capability-matrix.md) is the evidence record; this section
summarises its verdicts without adding claims.

### 3.1 File dialog

Framework side: `include/fns/kernel/dialog.h`, `Runtime::show_file_dialog`
(`docs/api.md:101`); tests `tests/dialog_test.cpp`; commits `9d4b5e5` (three-platform
implementation), `4ef7388` (default extension + Windows wide-char path).

- `xiaotu-inventory`: not used — self-built `IFileDialog` / `NSOpenPanel` paths.
- `mdpad`: in use — all four entry points go through `runtime.show_file_dialog`
  (`src/commands.cpp:148-200`); Windows fixes `343d5d9`; two-platform manual checkpoints
  recorded in `DOGFOODING.md` (commit `5d973a7`).
- `mote`: not used — even its Fenestra shells call self-built dialog code.

Chinese source: §3.1.

### 3.2 fs read/write & atomic write / `fs.stat`

Framework side at investigation time: `fs.read` / `fs.write` / `fs.list` in
`include/fns/kernel/fs_commands.h` + `src/kernel/fs_commands.cpp`, commit `9dbe1e8`, UTF-8
path fixes `36a799e` / `712f42f` / `2249905`. `fs.write_atomic` and `fs.stat` were worktree-only
then; they landed later in `95ca0c1`.

- `xiaotu-inventory`: not used — file IO goes through its own server and shell-side
  `native_io`.
- `mdpad`: partial — `fs.read` / `fs.write` are authorized and called; `fs.list` is called but
  not granted (hits the rejection fallback, so it is not effective usage); `fs.stat` /
  `fs.write_atomic` are never called.
- `mote`: not used — its Fenestra shells read/write through `core/editor_controller`.

Real-machine: `fs.read` / `fs.write` have mdpad Windows real-machine evidence
(`DOGFOODING.md` #25, commits `764eca9` / `6679308`, full-chain PASS for double-clicking a
Chinese path). `fs.stat` and `fs.write_atomic` have **no application use and no real-machine
verification**. Chinese source: §3.2.

### 3.3 Single-instance lock & argv forwarding

Framework side: `include/fns/kernel/single_instance.h`, `RuntimeConfig::single_instance_id`;
tests `tests/single_instance_test.cpp`; commits `a3012d1`, `cc9a938`, CLOEXEC fix `3211c79`,
UTF-8 argv helper `20d9193` / `534aa80`; Windows real-machine report
`docs/acceptance-windows-report.md` TC-SI-01/02/03 (build `568eafc`, feature commit `3fa6a95`).

- `xiaotu-inventory`: not used — self-built `CreateMutexW`.
- `mdpad`: in use — real-machine loop closed in `DOGFOODING.md` #15/#16 (commits `5528c8c`,
  `188a8ef`), forwarding re-verified in #25.
- `mote`: partial — Fenestra Windows shell only; the macOS shell does not set
  `single_instance_id`, and the Windows forwarding in that shell has **no real-machine
  acceptance record**; the default shipping shell has its own self-built forwarding.

Chinese source: §3.3.

### 3.4 Drag & drop

Framework side: `WebView::set_file_drop_handler`; tests `tests/file_drop_test.cpp`,
`tests/win32_file_drop_test.cpp`, `tests/win32_file_drop_integration_test.cpp` (gui); commits
`d3f715a`, `1a88933`. The `1a88933` commit message carries real-machine coordinates and drop
events (12600K + WebView2) — that is framework-layer real-machine verification.

- `xiaotu-inventory`: not used. `mdpad`: not used.
- `mote`: partial — Fenestra shells only (Windows and macOS call sites listed in the Chinese
  source); the default shipping shell is self-built; the Fenestra shell has **no application-level
  independent acceptance record**.

Chinese source: §3.4.

### 3.5 Tray

Framework side: `include/fns/kernel/tray.h` and three-platform implementations; tests start at
`tests/system_ui_test.cpp:154` but record calls via `FakePlatform`, which is not real-machine.

Verdict: the framework implements it, tests are fake-platform only, **no real-machine
verification and no application usage** (all three apps: not used). Chinese source: §3.5.

### 3.6 Multi-window

Framework side: `Runtime::create_window` (`docs/api.md:82`); tests
`tests/runtime_test.cpp:168`, `:434`; e2e sample `examples/multi_window_smoke/main.cpp`
registered as `e2e_multi_window` (`CMakeLists.txt:1048`), commit `0446b2d`.

- `xiaotu-inventory`: not used. `mdpad`: not used.
- `mote`: partial — Fenestra shells only. Its Windows real-machine fix commit `9253482` covers
  menu labels / repeated hotkeys / PDF callbacks and **does not constitute a dedicated
  multi-window real-machine acceptance**.

Chinese source: §3.6.

### 3.7 Auto-update (manifest / signature verify / download / apply)

Framework side: `updater/include/fns/updater/*` with updater tests, e2e `examples/update_smoke`,
commits `2d4dc65`, `20b8e1b`, `6fec351`, `4f935e8`; the auto-update chapter of `README.zh-cn.md`. The 2026-12-04
Phase B addendum (`relaunch(exe, argv)`, `ApplyStrategy::pre_apply`, the give-way release APIs)
was worktree state at that time; real-machine end-to-end status is tracked by pointer in the
Chinese source.

- `xiaotu-inventory`: not used — self-built update chain.
- `mdpad`: in use — `check_now` → `download_now` → `apply_update` → `relaunch`, real-machine
  end-to-end 0.1.0 → 0.2.0 PASS on macOS (`DOGFOODING.md` #18, commit `9288702`); on Windows
  only the "check update" button was exercised, the `apply_update` real-machine evidence is on
  macOS.
- `mote`: partial — **HEAD is not wired**; only the uncommitted worktree bridges
  `modules/update-fenestra/` into the two Fenestra shells (manifest/signature/download on
  Windows via the framework; macOS signature verify via `fns::updater::Keyring`, download/apply
  still Sparkle). No commit, no real-machine record.

> **Appended 2026-12-07, v2 rebuild (WP-0..WP-6 landed locally; CI and real machines not closed)**:
> (1) Everything above, including the `fns::updater` references inside the rows below, reads as the
> **v1 archive** `updater-back/` / `fns::updater_back` / test names suffixed `_back`, per the path
> calibration at the end of this file. The **v2 module** lives in `updater/include/fns/updater/*` +
> `updater/src/*.cpp` + `updater/tests/` behind `FENESTRA_ENABLE_UPDATER` (`CMakeLists.txt:380`), with
> 23 ctest names (`error` / `version` / `channel` / `updater_options` / `http_iface` / `manifest` /
> `keyring` / `release_state` / `trust` / `download` / `download_verify` / `feed` / `pe_probe` /
> `nsis_verify` / `apply` / `events` / `install` / `service` / `service_policy` / `security_level` /
> `pkg_sign` / `cancel_event`) plus the `release_chain_v2` release-chain case.
> (2) The account held so far is the **local machine** one only: five macOS postures (v2-only 110 /
> v2+SIGN 112 / archive-only 99 / all three gates 123 / default OFF 88, recomputed after WP-9), ASan
> 22/22, mutation anchors closed per stage (accounts in `docs/updater-v2-rebuild-plan.md` sections
> 16, 17 and 20).
> (3) **No real-machine evidence for v2**: Windows (silent NSIS plus post-install read-back plus
> `RelaunchNow`), macOS (`.app` swap plus startup install) and Debian13 (in-place AppImage) all lack a
> capture, so `apply` / `install` / `service` count as "automated verified, real machine unverified"
> and must not be upgraded from a local green. CI is likewise not booked.
> (4) e2e correction: `examples/update_smoke` is now registered at `CMakeLists.txt:1597-1598` and still
> links `fns_updater_back`; v2 has no page-level e2e sample yet (it moves with WP-8).
> (5) Downstream: the rows above call v1 APIs (`check_now` / `download_now` /
> `apply_update(package, strategy)`); migrating them, and switching the asset name from
> `manifest-<platform>.json` to a single `manifest-feed.json`, is WP-8 scope. **`xiaotu-inventory` does
> not link this repository's updater** (its self-built chain is cited per file in the row above), so the
> breaking v2 changes do not reach it — that point moves from inference to a checked fact.

> **Re-check 2026-12-07 (WP-9 / WP-10 round; overwrites the case counts and postures in items (1) and
> (2) above)**:
> (1') v2 unit tests = **24 cases** (the 22 listed plus `electron_feed` and `electron_chain`); the
> measured `add_test` span is `CMakeLists.txt:426-576`, the contract case `release_chain_v2` sits at
> :610 (block :599-618) and the module gate is still :378.
> (2') The five macOS postures, re-measured in fresh `build-cnt10-*` trees: default OFF **88** / v2-only
> **112** / v2+SIGN **114** / archive-only **99** / all three gates **125**. The ASan updater subset is
> **24/24** (the only red in the full ASan suite remains the known window-domain case
> `cocoa_window_lifetime`), and mutation anchors stay closed per stage (plan sections 16, 17, 20 and 21).
> (3') New capability: the client can now **read an electron-builder `latest.yml` directly**
> (`make_electron_feed_source`) - an adapter on the `FeedSource` seam, with zero lines changed in the
> trust order and in `updater.cpp`. That channel is only meaningful under **Simple with no registered
> public key**, and it **requires HTTPS unconditionally** for the feed address. The four honest semantic
> gaps stand: stagingPercentage is ignored, releaseNotes is single-line, prerelease versions are refused,
> blockmap is not read. Sources of truth: `docs/updater-v2-rebuild-plan.md` section 21 (Chinese, the
> only account) and `code-wiki/en/08-updater.md` section 10.
> (4') Item (3) above is **unchanged**: all evidence in this round is still local-machine (macOS ctest,
> ASan, mutations). Windows and Debian13 have no v2 end-to-end capture and CI is not booked, so no row
> may be upgraded from a local green.

> **Dated re-check (2026-12-07, after WP-11; overwrites only the line numbers in item (1'), not the case
> counts or postures)**: WP-11 inserted one source line, `tools/cli/src/release_trust.cpp` (with its
> comment, at `:100-101`), into the `fns_cli` source list, so **every `CMakeLists.txt` anchor after it
> shifted +2**: module gate :378 -> **:380**, v2 block :379-580 -> **:381-581**, `add_test` span
> :426-576 -> **:428-578** (`electron_feed` :570 -> **:572**, `electron_chain` :576 -> **:578**), the
> contract case `release_chain_v2` :610 -> **:612** (block :599-618 -> **:601-620**, the explicit
> "python3 missing" warning :600-604 -> **:602-606**, and the `if(TARGET fns-sign AND FNS_PYTHON3)`
> registration gate :605 -> **:607**), `target_link_libraries(fns_updater ...)` :404 -> **:411** (Windows
> `version wintrust` **:415**, macOS `Security` / `CoreFoundation` **:418**), the independent `fns-sign`
> gate at **:586-597** and the archived `*_back` block at **:253-374**. Counting `add_test(NAME` inside
> the v2 block still yields **24**, so the "24 cases" in (1') and the five postures **88 / 112 / 114 / 99 /
> 125** in (2') both stand. One extra drift that **predates** WP-11 is also recorded: the three
> `examples/update_smoke` anchors in item (4) measure, on the current tree, `if(FENESTRA_ENABLE_UPDATER_BACK)`
> at `:1638`, registration at `:1639-1640` and `fns_add_e2e_test(update_back ...)` at `:1732` (the
> `:1597-1598` in that item belongs to an older tree). Re-measurement method: `code-wiki/en/08-updater.md`
> section 11. Two further stale numbers were re-measured the same day: the home-page range cited by the
> auto-update item above, `README.zh-cn.md:534-684`, measures **`:539-822`** now (from the auto-update
> section heading up to the licence heading), and the `mdpad` / `mote` rows below belong to an older tree -
> today's read-only re-measurement and the v1 -> v2 verb-migration table are in
> `docs/evidence/updater-downstream-20261207/inventory.md` (which also records that mote's pin `a2aec74`
> predates WP-0, so mote is still compiling the v1 tree). The real-machine and CI verdicts are **unchanged**.

> **Dated re-check (2026-12-07, WP-12 async download surface; overwrites the case counts and postures in items (1') and (2'))**:
> (1'') v2 unit tests = **25** (plus `async_download`); the `add_test` span measures `CMakeLists.txt:430-580` (the new
> registration block is `:581-587`, `add_test(NAME async_download` at `:587`) and the contract case `release_chain_v2`
> is `:621`; the module option stays `:380` because it precedes both insert points. Conversion rule and the full
> anchor table: `docs/updater-v2-rebuild-plan.md` section 24 - lines <=408 unchanged, 409-578 **+2**, >=579 **+9**.
> (2'') The five macOS postures, each from a fresh binaryDir and `ctest -N` (measured in the main-line booking round,
> section 24.1) = default OFF **88** / v2 only **113** / v2+SIGN **115** / archive only **99** / all three gates **126**,
> i.e. **every posture that includes v2 gains +1** while the other two are byte-identical. ASan update-domain subset
> **11/11** (`build-wp12-asan`; instrumentation proven by 709 asan symbols plus an undefined `___asan_init`), and the
> three mutation anchors closed (cut the cancellation branch / cut the stop check at `download.cpp:261` / break the
> progress bridge - each red lands on a named assertion).
> (3'') New capability = **an official handle for fetching a package off the UI thread**: `download_update_async` /
> `AsyncDownload` (`valid` / `done` / `cancel` / a repeatable `get`) in `async.h`. Shape = **a thin wrapper**: it starts
> a thread, converts to a `std::stop_token` and delivers the terminal state, while the download still runs through the
> same `UpdateDownloader::download`, so cancellation, Range resumption, retries and digest verification are cell-for-cell
> identical to the synchronous entry (**a cancellation emits `update-cancelled` only, never `error`**; destroying the
> handle means `request_stop` plus `join`). This releases mote's "missing async" migration gate; the call-site mapping and
> the two genuine semantic differences (the `dest` parameter is gone, and there is no `max_attempts` counterpart) are in
> `code-wiki/en/08-updater.md` section 3 and the dated note under item 1 of section 9 in
> `docs/updater-electron-comparison.md`.
> **dated pointer correction (2026-12-08, main line)**: that pointer is half-dangling - the `max_attempts` ruling is
> **not** in comparison section 9 item 1 (whose dated note only overwrites the "no async download surface" row). The
> readable source of truth is the "main-line supplemental ruling (dated 2026-12-07 23:40)" block at the end of section 4
> of `docs/updater-v2-downstream-migration.md` = **owned by the downstream mapping table; v2 adds no configurable
> knob**. The comparison carrier cell is the "retry ceiling" row of `docs/updater-electron-comparison.md` section 6.
> v2 does not ignore retries: `updater/src/download.cpp:24` fixes `kMaxAttempts = 2`, and the first attempt resumes
> from `.partial` (`:184`, `:188-189`, `:220-221`) - what was removed is configurability, not the capability.
> This entry only repairs the pointer; nothing above it was changed.
> **dated pointer correction, second cell (2026-12-08, main line, same round)**: the entry above only repaired the
> `max_attempts` half - the vanished `dest` parameter is **not** in `code-wiki/en/08-updater.md` section 3 either
> (that section is 12 lines and contains no landing/target-path/`download_now` text). The readable source of truth is
> item 2 of section 4 in `docs/updater-v2-downstream-migration.md` (`download_now(info, dest)` becomes
> `download_update(info, platform, arch, ...)`, the landing directory comes from `config.h:52 download_dir`, and the
> return type is upgraded to `DownloadResult{path,bytes,digest}`), plus the "download landing" row at the end of the
> section 2 table in the same document.
> (4'') **The real-machine verdict is unchanged**: every WP-12 datum is macOS-local; Windows, Debian13 and CI were not
> run (this pen is fenced off from pushing, dispatching and releasing), and `UpdaterService::tick()` remains a
> synchronous entry - the service layer was not moved to async here.

Chinese source: §3.7.

### 3.8 About page

Framework side: `include/fns/kernel/about.h`, `src/kernel/about.cpp`,
`src/kernel/runtime_about.cpp`, `tests/about_test.cpp`, `docs/api.md:310` onward. At
investigation time all of this was untracked/uncommitted; it is now on `main` (base `85e0838`,
four-layer extension `e7089a7`). Application wiring was not re-checked in this re-check.

Dated Windows segments in the Chinese source (kept here as verdicts, all `fenestra` worktree
state at their writing dates):

- **#18② dual-window reuse race**: fixed by marshaling Main commands back to the platform UI
  thread (`tests/main_thread_dispatch_test.cpp` contract tests, ctest 80/80 + mutation red).
  WP3 re-check: CI windows job green; Win200 race flipped green; H255 100% reuse stayed
  single-window. The 150% DPI tier later passed in a real-operator UU slider round
  (2026-12-05): the size triple matched bit-for-bit against the pre-fix baseline, no
  regression. **Windows behavioural acceptance = two machines, three DPI tiers complete; the
  Debian13 real-machine behavioural tier stays CI-compile + contract tier.**
- **#21 last-window-exit contract**: all three backends honour
  `set_exit_on_last_window_closed`; Win200 real-machine `win32_window_lifetime` Passed with a
  mutation-red variant; Debian13 Xvfb `gtk_platform_lifetime` ALL PASS with a mutation-red
  variant.
- **#22 quit-threading contract**: `quit()` from any thread is well-defined; Win200
  `win32_quit_threading` Passed + mutation variant timeout-red; mac physical desktop
  `cocoa_quit_threading` Passed + mutation variant timeout-red. Evidence:
  `docs/evidence/fns22-20261205/`; see `docs/window-lifetime-quit.md` §3.2/§7.

Applications: `xiaotu-inventory` self-built about; `mdpad` partial (uncommitted worktree
wiring at investigation time, no real-machine record); `mote` not used (self-built).

Verdict (investigation time only): the framework capability existed in the worktree with unit
tests; it is now on the trunk. **At investigation time none of the three released applications
used it and there was no real-machine verification at all**; current application status must be
re-checked and cannot be inferred from this snapshot. Chinese source: §3.8.

### 3.9 Diagnostics & logging

Framework side: `include/fns/kernel/log.h` (rolling JSONL), `diagnostic.h`, `metrics.h`,
`crash.h`; tests `tests/log_file_test.cpp`, `tests/observability_test.cpp`,
`tests/crash_test.cpp`; commits `490146f`, `4c6278b`, `1668da8`, `2184c95`, `1a4e4e0`,
`31264ad`, `9d4b5e5`; Windows real-machine report TC-CR-01/02 (real crash on disk + restart
recovery).

- `xiaotu-inventory`: not used — self-built log.
- `mdpad`: in use — file log sink + crash handler on, per `DOGFOODING.md` #18 / #22 / #25;
  **the diagnostic event topics (`navigation.intercepted` / `csp.violated` / `asset.miss`) have
  no frontend subscription**.
- `mote`: partial — only the crash config goes through the framework; logging is self-built.

Real-machine: crash reporting/recovery has a framework-level Windows report; file logging has
mdpad real-machine usage. **Diagnostic-event frontend consumption has no application use and no
real-machine verification.** Chinese source: §3.9.

### 3.10 Menu & command table

Framework side: `include/fns/kernel/menu.h`, `Runtime::set_menu_bar` (`docs/api.md:105`); the
command table is generated by `fns gen bindings` (`tools/cmdgen/`); tests
`tests/standard_edit_menu_test.cpp`, `tests/cmdgen_test.cpp`,
`tests/generated_registry_test.cpp`; commits `cb644bb`, `d3f715a`, `5175718`; macOS default
main menu `9d88cb5`.

- `xiaotu-inventory`: not used — self-built `NSMenu`; commands go over server-side HTTP/JSON.
- `mdpad`: partial — the generated command table is in use; the menu is not actively used
  (relies on the framework's macOS default main menu when the menu is empty).
- `mote`: partial — only the Fenestra shells use the framework menu; the command table stays
  self-built; the Windows real-machine fix `9253482` covers menu labels / repeated hotkeys.

Chinese source: §3.10.

### 3.11 Deep links / file association

Framework side: `include/fns/kernel/file_association.h`,
`include/fns/kernel/protocol_registration.h`; `Runtime::enable_file_open_events` /
`take_pending_documents` / `enable_deep_link_events`; tests `tests/file_association_test.cpp`,
`tests/protocol_registration_test.cpp`; commits `cb644bb`, `0f68829`, `2056f83`, `cc9a938`;
Windows real-machine report TC-SI-02 (`deep_link.opened` through single-instance forwarding,
build `568eafc`). #6 Phase A (unified pipeline / classify / targeted delivery) was verified on
three platforms at **carrier level** (ee_harness, not a real application) in
`docs/evidence/external-events-20261204/` (macOS M1–M8, Windows W1–W4 + sign-out, Debian
D1–D3d; all "exactly once / targeted / no double-open on second launch" judgements green); the
per-cell tier is in `docs/external-events.md` §12. Application-level acceptance is deferred to
the mdpad migration (removing the `instance.forwarded` self-parsing heuristic).

- `xiaotu-inventory`: not used.
- `mdpad`: partial — Windows file association registered (`src/main.cpp:118-130`) and file
  open events wired; real-machine PASS on the H255 Windows machine (`DOGFOODING.md` item 4,
  commits `6679308`, `56b54ed`; #25 re-verified the Chinese path). **The deep-link URL scheme
  is not used** (`deep_link_scheme` unset).
- `mote`: partial — the macOS Fenestra shell enables file-open events and declares
  `CFBundleDocumentTypes`; Windows association is registered by its own Inno Setup, not the
  framework's `file_association`. **The deep-link URL scheme is not used**; the shell's
  association chain has no real-machine acceptance record.

Chinese source: §3.11.

### 3.12 Global hotkeys (#8 WP1)

Framework side: `include/fns/kernel/hotkey.h` + `src/kernel/hotkey.cpp` (combo parsing /
normalisation, table-driven `tests/hotkey_combo_test.cpp`); the Runtime registry and command
plane `src/kernel/runtime_hotkey.cpp` (`hotkey.register|unregister|list`, `exec_on=Main`,
same-named capabilities; hits post back to the UI thread plus `hotkey.pressed`); backends
`win32_hotkey.*` (message-only sink + `RegisterHotKey`), `cocoa_hotkey.*` (session-level
CGEventTap listener), `x11_hotkey_gtk.*` (root-window four-variant `XGrabKey` + BadAccess
rollback). Implementation `0caedeb`; design `docs/catchup-window-system.md` §3.1/§4; API
contract `docs/api.md` §5.

Verification tier (as recorded): contract tests `tests/hotkey_test.cpp` plus the mac
self-injection tap probe `tests/hotkey_cocoa_tap_test.mm` (HID self-injection, Passed on this
machine in an accessibility-permitted environment — that is e2e, **not real-machine
acceptance**). The 2026-12-05 real-machine round (driver `examples/system_showcase/main.cpp`,
evidence `docs/evidence/fns8-real-20261205/`): Win200 console-session injection + occupancy
conflict judgement group green (session-0 failure gle=1459 is a window-station constraint, not
the product); mac tap case `#80` Passed; Debian13 Xvfb register/conflict/coexist green but the
**trigger path is unprovable there** (a pure-C same-configuration counter-proof also fails to
fire ⇒ attributed to the Xvfb/xdotool key path, not fenestra's dispatch). **Physical
key-press tiers on all three platforms remain unrun (pending a real operator).**

Applications: `xiaotu-inventory`, `mdpad`, `mote` — not used (mote's accelerators are shell
menu accelerators, not framework global hotkeys). Chinese source: §3.12.

### 3.13 Autostart (#8 WP2)

Framework side: four optional Platform virtuals (`configure_autostart` / `autostart_supported` /
`set_autostart` / `autostart_enabled`, zero-break defaults), the Runtime guard and command plane
`src/kernel/runtime_autostart.cpp` (`app.autostart_set|get`), backends `win32_autostart.*`
(HKCU Run + readback path compare), `cocoa_autostart.*` (`SMAppService.mainApp`, macOS 13+),
`x11_autostart_gtk.*` (XDG autostart desktop entry, temp file + rename). Implementation
`84b72f7`; design `docs/catchup-window-system.md` §3.2/§4.

Verification tier (as recorded): contract tests `tests/autostart_test.cpp` (including the
true-state readback anchor — the caching mutation is measured red, 4 FAILs); unit tests never
touch the real registry / login items / home directory. The 2026-12-05 real-machine round:
Win200 `reg query` external readback + value-deleted-after-off green; mac real `SMAppService`
state readback across processes green; Debian13 `.desktop` content and deletion assertions
green. **Still unrun, honestly kept open: Win restart-launch (requires rebooting that machine),
mac System Settings visual check (`sfltool dumpbtm` needs root), Debian real-desktop session
launch.**

Applications: all three not used. Chinese source: §3.13.

### 3.14 Window state persistence (#8 WP3)

Framework side: pure-function segment `include/fns/kernel/window_state.h` +
`src/kernel/window_state.cpp` (`Window::apply_state`: clamp first, then backend
`apply_state_raw`); Runtime side `src/kernel/runtime_window_state.cpp` (restore during assembly,
close/exit snapshots, `window.get_state|apply_state` commands); configuration
`RuntimeConfig.window_state_file|restore_on_start`; `MonitorInfo` gained the four work-area
fields. Design contract `docs/catchup-window-system.md` §3.3.

Verification tier (as recorded): contract tests `tests/window_state_serialize_test.cpp` +
`tests/window_state_test.cpp`, green in the local mac ctest run. The 2026-12-05 three-platform
real-machine round (log lines + snapshot files byte-compared): Win200 / mac / Debian13 restore,
off-screen clamp fallback, corrupted-file fallback and maximize flag persistence all green,
with two environment notes recorded verbatim in the Chinese source (Xvfb without a WM does not
apply maximize geometry; the Debian maximize-read timing note is a driver-probe ordering
artifact). **Cross-DPI and dual-monitor unplug clamp remain unrun (pending a real operator on
H255).**

Applications: all three not used. Chinese source: §3.14.

### 3.15 Frameless windows / drag regions / transparency (#8 WP4)

Framework side: single-source pure functions `include/fns/kernel/window_frameless.h` +
`src/kernel/window_frameless.cpp`; `WindowOptions.frameless/transparent` and
`Window::set_drag_regions|start_drag|maximize|unmaximize`; command plane
`src/kernel/runtime_frameless.cpp`. Backends: Win `WS_POPUP` base + `WM_NCHITTEST` → HT codes +
DWM-gated `WS_EX_LAYERED` alpha-255 base + WebView2 fully transparent background; mac
transparent-titlebar + full-size-content style (deviation from the literal borderless wording
recorded as-is); X11 button-press filter → `begin_move_drag` / `begin_resize_drag` +
`set_decorated(FALSE)` + RGBA visual (opaque fallback without a compositor). Design contract
`docs/catchup-window-system.md` §3.4.

Verification tier (as recorded): contract tests `tests/window_frameless_test.cpp` (21-case hit
table; the truncation mutation is measured red, 3 FAILs), green locally on mac. The 2026-12-05
real-machine round: Win200 style-bit probe (caption bit 0, `WS_EX_LAYERED` present) + screen
grab green; mac screenshot of the rounded translucent panel green; Debian13 `xprop` /
`xwininfo Depth: 32` / liveness triple green (Xvfb screenshots come out all white — an
existing precedent, so the visual tier stays "style + depth + liveness" three-material). **Drag
/ edge-snap / resize feel, the mac style-deviation check, the real-compositor transparency
look, and X11 per-WM resize-rejection all remain pending a real operator.**

Applications: all three not used. Chinese source: §3.15.

### 3.16 Shell command set / sidecar (#9 WP1–WP4)

Framework side: `include/fns/kernel/shell_commands.h` + `src/kernel/shell_commands.cpp`
(`shell.execute/spawn/kill`, strict payload guards, template literal segments + `{n}`
placeholders, in-process kill registry); execution halves `shell_commands_exec_{win32,posix}.cpp`
— **no platform ever concatenates a shell command line**; configuration `[[shell.allowed]]`;
bundling via `fns build [[package.resources]]`; `fns init` ships a commented Fenestra.toml
sample. Tests: `tests/shell_commands_test.cpp`, `tests/shell_exec_test.cpp` (real processes
against the test's own stub) plus the `leak_probe cmds` steady-state regression
(`e2e_cmd_plane_leak`).

Verification tier (as recorded, 2026-12-05 real-machine round): mac local ctest 92/92 green;
**macOS + Debian13 full real-machine green** (Debian13 isolated fresh build 0 errors + xvfb
ctest 80/80; the sidecar end-to-end judgement group — PARSE → `$APPDIR` expansion → real
`git` run → space/Chinese/injection verbatim → EVIL/TEMPLATE `forbidden` → MISSING
`not_found` — byte-identical across the two platforms). **Win200 real machine (relay)**:
kernel-side chain green verbatim, 26 evidence files in `D:\fns9-wp4-evidence\`; the two reds
were both test/tool-side and root-fixed (`72fafd3` probe payload template literal; `601ef4d`
`fns build` non-ASCII path double-encoding fixed via wide-char). Per the Chinese source:
**the Windows fix is settled only by the CI windows job regression — before that settles this
must not be cited as "Windows fully green"; the external-network tier and the H255 real-machine
tier are unrun.**

Applications: all three not used. Chinese source: §3.16.

### 3.17 `http.fetch` framework proxy (#9 WP2)

Framework side: the transport layer was extracted from the updater into kernel-common
(`include/fns/kernel/http_transport.h` + `src/platform/http/{winhttp,curl,apple}.cpp`); all
three backends disable platform auto-redirect — the redirect loop is driven by the command
layer with per-hop `Location` checks against the origin allow-list (≤ 5 hops); command plane
`src/kernel/http_commands.cpp`; `[http]` configuration section; this gate is independent from
`[security].allowed_connect_origins`. Tests: `tests/http_commands_test.cpp` (Fake transport
guards + loopback real transport).

Verification tier (as recorded, 2026-12-05): mac local ctest loopback green; unix(curl) /
windows(winhttp) first-compile and loopback settled by real CI runners (@`80aedc1` green,
including the RouteSpec NSDMI gcc precedent); **Debian13 real machine** isolated fresh build +
xvfb ctest 80/80 green including the real-curl loopback redirect loop; the Windows loopback
fetch + transport-handle steady-state tier = windows CI `e2e_cmd_plane_leak` (after probe fix
`72fafd3`, awaiting CI re-verification). **The external-network real-machine tiers are
unrun.** Per the Chinese source wording: contract + loopback real transport verified on three
tiers, external tier not run.

Applications: all three not used. Chinese source: §3.17.

## 4. Three-part conclusions

### 4.1 Implemented but with no real-machine verification evidence (where dogfooding should go first)

1. **About page** (`about`) — implementation/unit tests were worktree-only at investigation
   time, now committed via `85e0838` / `e7089a7`; the only wiring then was mdpad's uncommitted
   worktree (not re-checked); "framework committed" ≠ "application adopted or accepted".
2. **Tray** — `src/kernel/tray.cpp` + three-platform implementations exist, but tests use
   `FakePlatform` only (`tests/system_ui_test.cpp:154` onward); no real tray acceptance record;
   all three applications unused.
3. **`fs.write_atomic`** — worktree implementation and tests only at investigation time; now on
   `main` via `95ca0c1`; no application calls then.
4. **`fs.stat`** — same; mdpad's worktree then authorized only `fs.read` / `fs.write`.
5. **Multi-window (dedicated real-machine)** — unit tests and e2e exist (`0446b2d`) but no
   real-machine acceptance report/checklist; mote's shell use is real but `9253482` covers
   menu/hotkey/PDF only and cannot stand in.
6. **Diagnostic-event frontend consumption** — `navigation.intercepted` / `csp.violated` /
   `asset.miss` have framework implementations and unit tests, but no application subscribes;
   no real-machine consumption record.
7. **mote's Fenestra-shell `fns_updater` bridge (worktree)** — untracked module + worktree-only
   CMake wiring + untracked unit tests; no commit hash, no real-machine or e2e record. The
   first path toward "the framework update module adopted by a real application", but it stops
   at the uncommitted worktree.
8. **Global hotkeys (#8 WP1, landed 2026-12-05)** — framework contract tests + mac tap
   self-injection green (`0caedeb`, see §3.12); the 2026-12-05 real-machine tier: Win200
   injection + conflict green, mac green, Debian register/conflict/coexist green with the
   trigger path unprovable under Xvfb. Remaining: physical key-press on all three platforms
   and application wiring.
9. **Autostart (#8 WP2, landed 2026-12-05)** — contract tests green with the readback anchor
   mutation-red (`84b72f7`, see §3.13); the 2026-12-05 real-machine tier green (registry
   readback/value deletion, SMAppService on/off readback, `.desktop` content/deletion).
   Remaining: restart/session actual launch (needs a real operator; reboots the machine) and
   application wiring.

### 4.2 Several applications each wrote their own copy (duplicate-implementation risk)

| Capability | Duplicate implementations | Concrete files |
| --- | --- | --- |
| File dialog | Fenestra / mote / xiaotu, three sets | Fenestra: `src/platform/*/*dialog*`; mote: `shell/win/dialogs.cpp`, `shell/mac/dialogs.mm`; xiaotu: `shell/win/main.cpp` (`IFileDialog`), `shell/mac/webview.mm` (`NSOpenPanel` / `NSSavePanel`) |
| Single instance | Fenestra / mote default shell / xiaotu, three sets | Fenestra: `src/kernel/single_instance*`; mote: `shell/win/main_window_documents.inc:57` (`FindWindowW`, commit `8c55319`); xiaotu: `shell/win/main.cpp:1844` (`CreateMutexW`) |
| Auto-update | Fenestra / mote / xiaotu, three sets (mote's worktree is switching manifest/verify/download to Fenestra) | Fenestra: `updater/`; mote: `modules/update/` + `shell/win/updater_win.cpp` + `shell/mac/updater.mm` (Sparkle), plus the untracked worktree bridge `modules/update-fenestra/`; xiaotu: `core/{include,src}/*update*` + `shell/win/{updater_win,update_downloader,shell_relayup}.*` + `shell/mac/updater.mm` (Sparkle) |
| About page | Fenestra / mote / xiaotu, three sets | Fenestra: `about.h` / `about.cpp` (uncommitted then, on `main` now); mote: `shell/win/about_dialog.cpp`, `shell/mac/about_window.mm`; xiaotu: `shell/win/main.cpp:1198`, `shell/mac/webview.mm:978` |
| Logging | Fenestra / mote / xiaotu, three sets | Fenestra: `src/kernel/log.cpp`; mote: `LogLine` at `shell/fenestra_win/mote_fenestra_win_shell.cpp:76` (the default shell logs on its own too); xiaotu: `shell/win/shell_log.cpp` |
| Menu / command table | Fenestra / mote / xiaotu, three sets | Fenestra: `menu.h` + `tools/cmdgen/`; mote: `core/command_table.h` + `shell/win/menus.cpp` + `shell/mac/menus.mm`; xiaotu: `shell/mac/webview.mm:972` (`NSMenu`) + server-side commands |
| Drag & drop | Fenestra / mote, two sets | Fenestra: `src/platform/*/...drop*`; mote: `shell/win/drop_target.cpp` + `NSDraggingDestination` under `shell/mac` |
| Multi-window | Fenestra / mote, two sets | Fenestra: `Runtime::create_window`; mote: the default shell's own window registry and `main.cpp` message loop (`shell/win/main_window*.inc`, `shell/mac/main_window.mm`) |

Risk notes (file facts only, no product judgement):

- Three implementations of one capability means the same class of platform pitfalls (Windows
  wide-char paths, dialog filter globs, update signature verify, single-instance fd inheritance)
  gets stepped on repeatedly. mdpad's `DOGFOODING.md` already records several (#25 argv
  encoding, #10 dialog thread constraint, #18 single-instance CLOEXEC).
- mote's default shell and Fenestra shell coexist with separate drag/multi-window/menu paths —
  the shape most likely to produce "shell A fixed, shell B still broken" regressions.

### 4.3 Framework had it at investigation time but no application used it

> This section describes the investigation-time point only; current commit status of "framework
> has it" is noted separately, and later external adoption is out of re-check scope.

| Capability | Original evidence | Note |
| --- | --- | --- |
| Tray | No `TrayIcon` / platform tray calls in all three apps; framework tests `FakePlatform` only | Possibly over-design (none of these three are tray-resident products), or simply not needed |
| Deep-link URL scheme | No app sets `deep_link_scheme` / calls `register_protocol`; the framework's only real-machine evidence for it is the forwarding chain in `docs/acceptance-windows-report.md` | File association is used by mdpad, but "URL-scheme deep links" have no demand evidence |
| `fs.write_atomic` / `fs.stat` | No calls in any of the three apps; the framework is committed (`95ca0c1`, tag `v0.1.1-beta.108`) | All three do whole-file overwrite writes; no atomic-write / stat demand evidence yet |
| About page | Framework committed (since `85e0838`, extended by `e7089a7`); no released app used it; mdpad wiring stayed uncommitted | A new capability, possibly being adopted by mdpad; today it can only be called "framework has it, applications do not use it" |

## 5. Unconfirmable items / evidence boundary

- **Close/quit/session-end coverage boundary (checked 2026-12-03)**: `window.close_requested`
  covers ordinary window close on macOS, Windows and Linux (`WM_CLOSE` / GTK `delete-event`).
  Application-level `quit_guard` ordinary-quit interception is macOS-arm only (Cmd+Q, menu
  quit, Dock quit); with `quit_guard.save` registered it is a three-way "save / discard /
  cancel", otherwise it degrades to two-way. System session end goes uniformly through
  `app.session_end`: Windows `WM_QUERYENDSESSION` (`query`) can veto synchronously when a dirty
  window exists and `guard_session_end` is on (except `ENDSESSION_CRITICAL`); `WM_ENDSESSION`
  (`end`) only notifies and triggers a synchronous save. On Linux, GTK query-end, logind
  `PrepareForShutdown` / `SessionRemoved` and SIGTERM are all reported as `end` — they can try
  to flush synchronously but cannot veto shutdown or logout. Therefore neither #19 nor quit
  interception can be summarised as "interceptable on all platforms": Windows has a cancellable
  session-end query, Linux can only wrap up. Details in the "system session end" section of
  `docs/api.md`.
- **mote's Fenestra-shell real-machine scope is unconfirmable**: only commits `9253482`
  (Windows real-machine fix) and `8bdb7e7` (macOS quit interception) exist, with no full
  acceptance checklist like `docs/acceptance-windows-report.md`; single-instance forwarding,
  drag & drop, file association and the worktree's new `fns_updater` bridge on that shell can
  only be written as "no record seen".
- **mdpad's about page and fs.stat**: at investigation time only worktree wiring/call state was
  visible, uncommitted; this document keeps the record as of then. The framework capability has
  since landed on `main`, but whether mdpad itself committed, authorized, and completed
  real-machine acceptance was not re-checked.
- **xiaotu-inventory**: confirmed not to consume Fenestra (0 references repository-wide), so
  the question "framework capability unverified" does not apply to it; its self-built
  implementations only feed the duplicate-implementation conclusion.
- **Diagnostic events**: the framework implements them with unit tests, but no application
  subscribes; whether any real-machine consumption exists is unconfirmable.
- **Tray**: three-platform implementations exist, but the repositories contain no real-machine
  screenshots / acceptance records — unverified.

## 6. Evidence index (per repository)

**fenestra**

- Single instance / deep links / crash / accessibility / async IPC real-machine reports:
  `docs/acceptance-windows-report.md` (build `568eafc`, feature commit `3fa6a95`)
- Dialog: `tests/dialog_test.cpp`; `9d4b5e5`, `4ef7388`
- fs: `tests/fs_commands_test.cpp`; `9dbe1e8`, `36a799e`, `712f42f`, `2249905`;
  `fs.write_atomic` / `fs.stat` were uncommitted at investigation time, committed later as
  `95ca0c1`
- Single instance: `tests/single_instance_test.cpp`; `a3012d1`, `cc9a938`, `3211c79`
- Drag & drop: `tests/file_drop_test.cpp`, `tests/win32_file_drop_integration_test.cpp`;
  `1a88933`
- Tray: `tests/system_ui_test.cpp` (`FakePlatform`); `cb644bb`
- Multi-window: `tests/runtime_test.cpp`, `examples/multi_window_smoke`; `0446b2d`
- Update: `updater/tests/*`, `examples/update_smoke`; `2d4dc65`, `20b8e1b`, `6fec351`, `4f935e8`
- About page: `tests/about_test.cpp`; untracked at investigation time, committed later as
  `85e0838`, extended as `e7089a7`
- Log / crash / diagnostics: `tests/log_file_test.cpp`, `tests/crash_test.cpp`,
  `tests/observability_test.cpp`; `490146f`, `4c6278b`, `2184c95`, `1a4e4e0`, `31264ad`
- Menu / command table: `tests/standard_edit_menu_test.cpp`, `tests/cmdgen_test.cpp`;
  `cb644bb`, `d3f715a`, `5175718`, `9d88cb5`
- File association / protocol: `tests/file_association_test.cpp`,
  `tests/protocol_registration_test.cpp`; `cb644bb`, `0f68829`, `2056f83`

**mdpad**

- Real-machine / dogfood records: `DOGFOODING.md` (#10 dialog thread, #14 file open,
  #15 single instance, #17 fs roots, #18 update end-to-end, #19 close interception / dialog,
  #25 Chinese argv / file association)
- Dialog: `src/commands.cpp:148-282`; `d87ce4f`, `343d5d9`, `5d973a7`
- fs: `src/main.cpp:109-110`, `frontend/src/main.ts:76/100/239`; `75bd335`
- Single instance: `src/main.cpp:69`, `:127-130`; `5528c8c`, `188a8ef`
- Update: `src/commands.cpp:70-124`; `9288702`
- About page: uncommitted worktree `src/main.cpp:75-80`, `frontend/src/main.ts:306-311`
- File association: `src/main.cpp:118-130`; `56b54ed`, `6679308`

**mote**

- Fenestra shells: `shell/fenestra_win/main.cpp`, `shell/fenestra_mac/main.mm`
- Single instance: `shell/fenestra_win/main.cpp:56`; no real-machine record seen
- Menu: `shell/fenestra_win/mote_fenestra_win_shell.cpp:962`, `shell/fenestra_mac/main.mm:73`;
  real-machine fix `9253482`
- Drag & drop: `shell/fenestra_win/mote_fenestra_win_shell.cpp:884`,
  `shell/fenestra_mac/mote_fenestra_shell.mm:276`
- Multi-window: `shell/fenestra_win/mote_fenestra_win_shell.cpp:1721`,
  `shell/fenestra_mac/main.mm:185`
- File open: `shell/fenestra_mac/main.mm:96`, `:317`; `shell/fenestra_mac/Info.plist.in`
- Self-built capabilities: `shell/win/dialogs.cpp`, `shell/mac/dialogs.mm`, `modules/update/`,
  `shell/win/updater_win.cpp`, `shell/mac/updater.mm`, `core/command_table.h`
- Update bridge (worktree, uncommitted):
  `modules/update-fenestra/include/mote/update_fenestra.h`,
  `modules/update-fenestra/src/update_fenestra.cpp` (untracked); the `native/CMakeLists.txt`
  worktree diff defines `MOTE_FENESTRA_UPDATER=1` for `MoteFenestraWin` / `MoteFenestra` and
  links `mote_update_fenestra`; the `#if defined(MOTE_FENESTRA_UPDATER)` branches in
  `shell/win/updater_win.cpp` and `shell/mac/updater.mm` take effect only in the worktree.
  HEAD `8bdb7e7` contains none of this

**xiaotu-inventory**

- Not-a-Fenestra evidence: repository-wide `grep -ri fenestra` 0 hits; `CMakeLists.txt` has no
  `FENESTRA_ROOT` / `add_subdirectory`
- Self-built dialog: `shell/win/main.cpp` (`IFileDialog`), `shell/mac/webview.mm:251/360/451/731`
- Self-built single instance: `shell/win/main.cpp:1844`
- Self-built update: `core/update*`, `shell/win/updater_win.cpp`, `shell/win/shell_relayup.cpp`,
  `shell/mac/updater.mm`
- Self-built about: `shell/win/main.cpp:1198`, `shell/mac/webview.mm:978`
- Self-built logging: `shell/win/shell_log.cpp`
- Self-built menu: `shell/mac/webview.mm:972`

## 7. Ledger and catch-up issue index (pointers, not evidence)

> This section is not capability evidence; it is an index of GitHub issues
> ([LinYuwei82/fenestra/issues](https://github.com/LinYuwei82/fenestra/issues)). Judgements live
> in the issues themselves; when an issue closes or changes, update this section from the live
> state — never infer implementation status from this section.

**Dogfood ledger (frozen until the 2026-12-16 retrospective, source: mdpad `DOGFOODING.md`)**

| Issue | Work group | Absorbed blockers |
| --- | --- | --- |
| [#3](https://github.com/LinYuwei82/fenestra/issues/3) | WP1 · init app-name validation and template-switch cleanup | dogfood #2 / #4 / #3 |
| [#4](https://github.com/LinYuwei82/fenestra/issues/4) | WP2 · bindings generation errors + import-path closure | dogfood #7 / #8 |
| [#5](https://github.com/LinYuwei82/fenestra/issues/5) | WP3 · command context / thread diagnostics / interactive timeout | dogfood #9 / #10 / #11 |
| [#6](https://github.com/LinYuwei82/fenestra/issues/6) | WP4 · unified runtime entry for external events | dogfood #14 remainder (Win/Linux runtime) / #15 / #16 |
| [#7](https://github.com/LinYuwei82/fenestra/issues/7) | WP5 · fs capability granularity + per-file temporary scope | roadmap item 8 / #17 conclusion |

**Catch-up items (capability gaps versus Tauri, ledger opened 2026-12-03)**

| Issue | Content |
| --- | --- |
| [#8](https://github.com/LinYuwei82/fenestra/issues/8) | Global hotkeys / autostart / window-state / frameless drag + transparency |
| [#9](https://github.com/LinYuwei82/fenestra/issues/9) | Capability-governed shell/sidecar and http commands |
| [#10](https://github.com/LinYuwei82/fenestra/issues/10) | `fns release` one-stop release pipeline |
| [#11](https://github.com/LinYuwei82/fenestra/issues/11) | English documentation + 2–3 real showcase applications |
| [#12](https://github.com/LinYuwei82/fenestra/issues/12) | Frame-codec fuzz + macOS/Linux real-machine acceptance + long-run soak evidence |
| [#28](https://github.com/LinYuwei82/fenestra/issues/28) | Window runtime primitives / material effects / generic message box / http streaming (design draft = `docs/catchup-window-system.md` §9, not yet approved) |
| [#29](https://github.com/LinYuwei82/fenestra/issues/29) | Size-benchmark history: same-machine Tauri control / cross-platform × delivery-artifact measurement / making size tiers part of release and its cost (mac arm64 baseline archived in `docs/evidence/fns-size-20261206/`; Windows / Debian and the delivery-artifact surface untested) |

Relationship to sections 4/5: after catch-up item #8 lands, §2 of this matrix and the per-capability entries must be backfilled according to the §1 status vocabulary; "an issue was opened" never stands in for any verification tier.

(Appended 2026-12-07, path calibration) The update module has been renamed to an archive:
`updater/` -> `updater-back/`, `fns::updater` -> `fns::updater_back`, `fns_updater` ->
`fns_updater_back`, gate `FENESTRA_ENABLE_UPDATER` -> `FENESTRA_ENABLE_UPDATER_BACK`
(`fns-sign` moved to its own `FENESTRA_ENABLE_SIGN`); Ed25519 and the loopback HTTP stub were
neutralised into `crypto/` and `tests/support/`. Every `updater/…`, `fns::updater::…` and
`FENESTRA_ENABLE_UPDATER` mention in this file and in `docs/catchup-*.md`,
`docs/updater-win-apply.md`, `docs/external-events.md`, `docs/shell-http-commands.md` that predates
that change must be read against the `updater-back/` side (historical prose and the downstream
`mdpad`/`mote` snapshots keep their original names because they describe the tree as observed).
Rebuild scope: `docs/updater-v2-rebuild-plan.md`.

(Appended 2026-12-07, second entry, the boundary of that same calibration) **`updater/`,
`fns::updater`, `fns_updater` and `FENESTRA_ENABLE_UPDATER` have been reclaimed by the v2 module**
(`CMakeLists.txt:380`, manifest lineage `schema: 2` + `format: "fns-v2"`). The rule above therefore
applies only to prose that predates the WP-1 rename commit; those names appearing **after** 2026-12-07
read as v2. The discriminator is the shape being described: `check_now`, `public_key_hex`, a single
`url` with a hex `sha256`, or the one-argument `apply_update` overload means the v1 archive;
`manifest-feed.json`, `files[]`, a base64 `sha512`, `AutoUpdater` / `UpdaterService` / the event stream
means v2. The v2 addendum in section 3.7 follows that convention.

> **dated cross-repo anchor correction (2026-12-08 00:38, main line)**: The mote and xiaotu line numbers cited in this file drifted with the downstream 12-07 "split oversized sources" refactor (mote HEAD a787bd3, split pen ac0cb95; xiaotu split pen 0d83ae4). Current coordinates and verbatim criteria are pinned in the "dated cross-repo anchor read" table at the end of docs/updater-electron-comparison.md. Body text of this file is not rewritten.
