# 12 CI and Release Chain (.github/workflows)

> Four workflows: `ci.yml` (356 lines), `release.yml` (496 lines), `docs.yml` (19 lines), `fuzz-nightly.yml` (101 lines). Credential wording source of truth: the "releases and code signing" chapter of `README.zh-cn.md` (Chinese manual) + `docs/catchup-release-chain.md`.

## 1. ci.yml (push main + pull_request, `ci.yml:6-9`)

| Job | Runner | Contents |
| ---- | ---- | ---- |
| `windows` | windows-2022 | fixed `SOURCE_DATE_EPOCH` → VS17 2022 x64 configure → build → ctest → **`fns-gen --check`** (double drift check: `examples/commands.h`→`generated` and `demo_commands.h`→`generated/demo`) → second configure dir `build-pack -DFENESTRA_ENABLE_UPDATER_BACK=ON` + ctest → `test_windows_signing.ps1` self-signed round trip → `sign_windows.ps1` only when ATS/PFX secrets exist → `cpack -G ZIP` (renamed `*-unsigned.zip` without credentials) → the zip must contain `*/bin/fns_plugin_host.exe` → artifact |
| `unix` | matrix [ubuntu-24.04, macos-latest] (:94-97) | apt dependencies (gtk-3/webkit2gtk-4.1/libsecret/curl/sqlite/zstd/x11/xrandr/xvfb) → `-DFENESTRA_ENABLE_UPDATER_BACK=ON` (Linux also adds SQLITE) → ctest → macOS codesign+notarize (`ditto` zip) → `cpack -G TGZ` (unsigned fallback) → the tar must contain `/bin/fns_plugin_host` |
| `perf` | matrix [ubuntu-24.04, windows-2022] | `FENESTRA_ENABLE_BENCH=ON` + `FNS_BENCH_BUDGET=off` → 3 rounds of `fns_bench` → `check_binary_size.py 3145728` → `bench_history.py --tolerance 0.30 --baseline-window 10 --block-regression` (criterion in [11 §2](11-testing-quality.md)) → upload history |
| `bench-history` | needs: perf, push/dispatch only (`permissions: contents: write`) | merges/dedupes/sorts jsonl → pushes to the dedicated branch `bench-history` |
| `quality` | **ubuntu-26.04** | clang-tidy + pip `clang-format==21.1.8` → `format.sh --check`, `check_line_limit.py`, `test_bench_history.py`, `check_deprecated_apply.py`, `gen_sbom.py`, `bash -n` + AppImage `--stage-only`, clang-tidy covering `src/kernel/` and `src/platform/(null|linux)/` (excluding `_win32.cpp`). Why 26.04: Ubuntu 24.04's clang-tidy 18 hides C++23 `<expected>` behind the `__cpp_concepts` gate (moved to ubuntu-26.04 + dynamic `libclang-rt-${major}-dev`, precedent archived) |

## 2. release.yml (the release chain behind the manual gate)

Triggers: `push: tags ['v*']` + `push: branches [main]` + `workflow_dispatch` (inputs `publish`, `windows_nsis`); `permissions: contents: write`; `concurrency: release-<ref>` does not cancel in-flight runs.

- **publish job hard condition**: `(push && tag) || (dispatch && publish=='true')` — **pushing main no longer auto-flips beta** (gate commit `2fb9d98`; the gate takes effect within the tree being pushed).
- `meta`: tag→stable uses the original tag; dispatch+publish+main→`vX.Y.<patch+1>-beta.<run_number>` (prerelease); semver validation.
- `windows/macos/linux`: each pins `SOURCE_DATE_EPOCH`, `-DFENESTRA_ENABLE_UPDATER_BACK=ON` (Linux adds SQLITE), build+ctest, signs/notarizes only with credentials, packages; **the NSIS step is gated by `vars.FNS_WINDOWS_NSIS == 'true' || inputs.windows_nsis == 'true'`** (off by default = legacy behavior, zip only; when on, the windows manifest url points at the NSIS `.exe`); outputs signing/notary status; uploads artifacts.
- `publish` step: build `fns-sign` → `gen_release_manifest.py --assets dist --out-dir manifests --version --release-seq --channel --base-url --notes --signer` → assemble notes → `gh release create/upload --clobber` (3 backoff retries) → optional Gitee API (skipped with a warning when `GITEE_TOKEN` is absent) → **npm publish only for stable** (`release.yml:475-496`: `npm version --allow-same-version` → `npm publish --access public`, `npm view` pre-check for idempotency).

### Artifacts and the manifest system

Uniform three-platform naming `Fenestra-<version>-<platform>` (`windows-x64.zip` / `macos.zip` / `linux-x64.tar.gz`; `-unsigned` appended when signing credentials are missing). Two manifests per platform:

- `manifest-<platform>.json`: the Ed25519-signed envelope (usable directly as the updater's `manifest_url`);
- `manifest-<platform>.payload.json`: the pre-signing raw payload (for audit).

Stable clients pin the address `releases/latest/download/manifest-windows.json` (latest points only at formal releases); beta uses the corresponding tag's asset address. `release_seq` = the run number (monotonically increasing).

## 3. Signing credential matrix (Secrets — missing means "effective when ready" degradation, never blocking)

| Domain | Secret / Variable | Notes |
| ---- | ---- | ---- |
| Windows Authenticode | `FNS_SIGN_PFX_BASE64` + `FNS_SIGN_PFX_PASSWORD` (or the Azure Artifact Signing path, `sign_windows.ps1` prefers Trusted Signing) | missing → `FNS_SIGNING_STATUS=unsigned` |
| macOS | `FNS_MACOS_SIGN_P12_BASE64` / `_PASSWORD` / `FNS_MACOS_SIGN_IDENTITY` (optional) | missing → artifacts `*-unsigned` |
| macOS notarization | `FNS_NOTARY_APPLE_ID` / `FNS_NOTARY_PASSWORD` / `FNS_NOTARY_TEAM_ID` | missing → only notarization is skipped |
| Update manifest | `FNS_UPDATE_SIGNING_KEY` (128-hex Ed25519 private key) | missing → the payload is still produced but signing is skipped; current project public key `f091ff95…8eeaba` (recorded in `README.zh-cn.md`), rotation must sync the in-app `public_key_hex` |
| Gitee mirror | `GITEE_TOKEN` + Variables `GITEE_OWNER`/`GITEE_REPO` (default `lin-yuwei168/fenestra`) | missing → warning, skipped |
| npm | `NPM_TOKEN` (stable only; warning + skip when unconfigured, GitHub Releases unaffected) | — |

`fns-sign` has no keygen (keys generated offline); local self-test chain `scripts/test_windows_signing.ps1` (temporary self-signed certificate; a matching signer thumbprint means the chain works).

## 4. Relationship to the CLI release chain (`fns release`)

`.github/workflows/release.yml` still runs the pre-existing steps (an orchestration shell); `fns release` ([06 §7](06-cli.md)) reuses the same scripts (`gen_release_manifest.py`/`sign_macos.sh`/`notarize_macos.sh`/`sign_windows.ps1`/`package_appimage.sh`). Converging to "the workflow only injects credentials + calls `fns release --yes`" is a **separate default-flip** item and has not happened; new release-chain switches default to the old behavior (e.g. the NSIS gate).

## 5. docs.yml and fuzz-nightly.yml

- **docs.yml**: triggers on `docs/**`, `mkdocs.yml`, itself; python 3.13 + `pip install mkdocs-material`; **`check_docs_i18n_parity.py` first, then `mkdocs gh-deploy --force --strict`** (`pymdownx.snippets check_paths` makes a missing snippet fail the build; `exclude_docs: acceptance-*.md`). Site: <https://linyuwei82.github.io/fenestra/>.
- **fuzz-nightly.yml**: cron `17 3 * * *` + dispatch (input `max_total_time`, default 3600); matrix [ubuntu-26.04, macos-latest]; Linux apt clang + dynamic package name `libclang-rt-${major}-dev`, macOS `brew install llvm` (Apple clang lacks the fuzzer runtime); `-DFENESTRA_BUILD_TESTS=OFF -DFENESTRA_ENABLE_FUZZING=ON`; builds only `fns_frame_fuzz`; `tests/fuzz/seeds/*` as the initial corpus; parameters `-max_len=8192 -rss_limit_mb=4096 -artifact_prefix=fuzz-crash-`; uploads crashers on failure, always uploads the corpus.

## 6. Release-operations cautions (settled precedents)

- An ungated publish in CI = an ordinary push releases on your behalf — check remote tags rather than our own commands; a gate only takes effect inside the tree being pushed (add the gate before pushing).
- Cancelling a running release: before publish starts, cancel the run via api POST and verify three things (run cancelled / publish cancelled / 0 tags pointing at the sha); cancel convergence is asynchronous, do not judge completion too early.
- Tags pin the verified commit; publishing/tagging requires explicit authorization; mirror (Gitee) parity needs a second confirmation at download time (the asset list is fixed the moment the manifest is generated).
