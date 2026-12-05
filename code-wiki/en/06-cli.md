# 06 fns Engineering CLI (tools/cli)

> Target `fns_cli`, output name `fns` (`CMakeLists.txt:84-110`): 17 source files, links `fns_cmdgen` + `fns_icon`, plus `ws2_32` on Windows. Entry `src/main.cpp` routes; shared pieces in `cli_common.{h,cpp}` (fail/env/minimal JSON/`git_no_prompt_prefix`/`.gitignore` coverage detection etc., `cli_common.h:10-48`) and the process wrapper `proc.{h,cpp}`.

## 1. Subcommand master table

| Command | Implementation | Behavioral highlights |
| ---- | ---- | ---- |
| `fns init <dir> [--template NAME]` | `main.cpp:51-81` `command_init` | creates `src/`+`frontend/`; `remove_template_frontend_files` cleans conflicting-template leftovers; `scaffold_project` writes `main.cpp/commands.h/CMakeLists.txt/Fenestra.toml`; `write_frontend_template` writes the frontend; `scaffold_commands` calls `fns::cmdgen::generate` directly for the initial bindings |
| `fns embed <frontend> <out.cpp>` | `embed.cpp:218-238` | see §3; zstd by default, hard error without zstd plus a `--compress=none` hint |
| `fns gen bindings <input.h> [outdir] [--ts-out dir] [--check]` | `main.cpp:277-313` | forwards to the cmdgen library; outdir defaults to `generated`; extra arguments fail |
| `fns icon <src.png> [outdir=build/icons]` | `icon.cpp` | see §4 |
| `fns build --dir <app>` | `main.cpp:166-209` + `90-132` | embed → CMake configure (Windows forces `-G "Visual Studio 17 2022" -A x64`, others `-DCMAKE_BUILD_TYPE=Release`) → `--build --config Release --parallel` → copy resources per `Fenestra.toml [[package.resources]]` (`package_resources.cpp`); `run_build_command` streams merged stdout/stderr, re-prints the last 40 lines on failure; needs `FENESTRA_ROOT` to locate the framework repo |
| `fns dev --dir <app>` | `main.cpp:236-275` + `dev_server.cpp` | see §5 |
| `fns package --dir <app> [--out] [--targets zip,dmg,nsis,msi,deb,appimage]` | `package_cmd.cpp:364-461` | see §6 |
| `fns release --dir <app> [--dry-run \| --yes \| status]` | `release.cpp:243-270` | see §7 |

The global compression switch `--compress=zstd|none` / `--no-compress` only applies to `embed|build|dev` (`main.cpp:350-376`). `print_usage` (`main.cpp:315-337`) is the source of truth for the command-surface wording.

## 2. Template system

- Full template name set (`templates.cpp:327-333`): `plain, vue, react, vanilla-ts, vue-ts, react-ts, svelte, solid`; validated by `is_known_template`.
- Three base templates (raw-string contents): `templates.cpp:19-280` (plain/vue/react index/script/style/package.json), file lists `kPlainFiles/kVueFiles/kReactFiles` (:281-305), the template-switch cleanup list includes `src/App.svelte`, `src/main.jsx|ts|tsx` (:314).
- Extra templates: `templates_extra.cpp:13-415` (vanilla-ts/vue-ts/react-ts/svelte/solid) + `write_extra_template`.
- Shared pieces `templates_common.{h,cpp}`: `TemplateFile`, `slugify`, `write_text`, `write_files` (substitutes the `@NAME@/@SLUG@/@FNS_CLIENT_VERSION@` placeholders, :79-92), `client_dependency_version() = "^" + fns::kernel::kVersionString` (:73-77, npm package version tracks the framework), `make_vite_config` (hardcodes `server.host="127.0.0.1"`, :94-100).
- C++ project skeleton `templates_project.cpp`: `kCommandsHeader/kCommandsSource/kProjectMainTemplate/kProjectCMakeTemplate/kProjectTomlTemplate` (the Fenestra.toml sample is commented out by default, includes secret-placement guidance :160); `scaffold_project` (:165-176), `scaffold_commands` (:178-194, registry into `generated/`, TS bindings into `frontend/src/generated`).

## 3. embed asset format (`embed.cpp`)

1. `collect_assets` recurses + **sorts for reproducibility** (:54-78).
2. `compress_zstd` (:100-121, checksum enabled); `store_asset` falls back to storing raw bytes when compression made the asset bigger (:123-132).
3. Generates C++ (:155-185): one `kFileN[]` byte array per asset + `kFileNStored/kFileNOriginal` constants; `kManifest[]` holds `fns::kernel::AssetEntry{logical, ptr, stored, original, AssetCompression::Zstd|None}`.
4. Compile-time guardrail (:188-193): Zstd entries present but `FENESTRA_HAS_ZSTD` undefined → `#error` (prevents "compressed at embed time, never decompressed at runtime, everything 404s").
5. Entry point `make_embedded_assets()` (:195-199) → wired into the app via `config.asset_provider`.

## 4. icon (`icon.cpp`)

One source image (PNG/JPEG, decoded with stb) yields three sets: `kIcoSizes={16,24,32,48,64,128,256}`, `kIcnsSizes={16..1024}`, `kPngSizes={16..1024}` (:22-24); hand-written ICO container (PNG payloads, :111-137) + hand-written ICNS container (type mapping :142, container :164-181) + PNG set (:228); outputs `icon.ico`/`icon.icns`/`png/icon-<size>.png`. Image decoding depends on the `fns_icon` target (vendored stb, warnings suppressed, `CMakeLists.txt:113-122`).

## 5. dev server (`dev_server.{h,cpp}`)

- `is_loopback_dev_host` (:151): **accepts only `127.0.0.1`/`localhost`**; `--host 0.0.0.0` or any non-loopback address errors out immediately (same rule at `main.cpp:238-241`).
- With a `dev` script (`has_dev_script` :51) → `DevServer::start` (:155) spawns `npm run dev --host 127.0.0.1 --strictPort`, readiness probed by `port_reachable` 200ms connects (:74, `ready_timeout_ms=30000`); once ready, injects `FNS_DEV_SERVER_URL` to load the Vite page; `stop` terminates the dev server on exit (:248-256).
- `--no-vite` falls back to `FNS_DEV_ASSETS` directory assets + `FNS_DEV_RELOAD=1` fingerprint polling (kernel `DevReloader`).
- `--strict-csp` injects `FNS_STRICT_CSP=1` to force production CSP (always set in CI e2e).

## 6. package (`package_cmd.cpp`)

Target whitelist `zip|dmg|nsis|msi|deb|appimage` (:416), filtered per platform by `target_supported_here`:

- **zip direct** (:116): hand-written zip writer, collects bundle artifacts.
- **DMG** (:142-239): assembles a staging directory + produces the image with `hdiutil` (macOS).
- **AppImage** (:266-322): invokes linuxdeploy (`find_program`; when missing it "goes gray" — skipped with a stated reason, never falsely green, around :407).
- **nsis/msi/deb** (:324-360): forwards to CPack (requires `build/CPackConfig.cmake`; NSIS script `packaging/fenestra.nsi`, MSI via WIX, DEB via CPack DEB).
- Resource copying shares `package_resources.cpp` (non-ASCII path segments handled with wide characters; precedent in commit `601ef4d`).

## 7. Release stage machine (resumable; wording source of truth `docs/catchup-release-chain.md`)

### 7.1 Configuration model `release_config.{h,cpp}`

`ReleaseConfig{targets, channel, secret_key_ref, public_key(64hex), github_repo, tag_prefix="v", notarize_profile, notes_file, version}` (`release_config.h:12-55`), from the `Fenestra.toml [release]` section. Private-key references **accept only the `env:VAR` (value = path) and `file:PATH` prefix whitelist**; `SecretRefState{kFileOk,kBadRef,kMissing,kInRepo}` — a reference inside the project directory not covered by `.gitignore` = **in-repo detection, run refused**. `resolve_github_repo` resolves the remote.

### 7.2 Secrets and remotes

- `release_secret.{h,cpp}`: `SecretKeyFile` RAII — materialized during signing as a **0600 random-named** hex file in the system temp dir, deleted at stage end (`release_secret.h:13-33`); `resolve_signer` order `FNS_SIGN_PATH` → next to fns → PATH.
- `release_remote.{h,cpp}`: `gh_release_view/local_sha256/gh_upload_asset/gh_create_draft/gh_publish/tag_on_remote(tri-state: yes/no/unknown)/push_tag/count_prefixed_tags` (:12-51).

### 7.3 State machine and gates `release_pipeline.cpp`

- `load_release_state/save_release_state` (:147-185) read/write `.fns-release/<version>/state.json` (`{"version","tag","seq","sha","done":[...]}`); `ReleaseState::has` (:138) — **completed stages auto-skip, resuming from the breakpoint** (v1 has no `--only`).
- `gate_allows` (:188-210): `--yes` passes through; **a non-interactive terminal without an explicit `--yes` always stops** (the interaction gate before writing to remotes).
- `assemble` (:58-134) preflight: fns-sign/gh/scripts directory/secret reference/tag consistency.
- `release_execute` (:212-255) step order:

  ```
  plan → build → package → sign(binary)(non-blocking) → manifest → sign(manifest)
       → verify → upload-assets → tag → publish-release → status
  ```

### 7.4 Stages (`release_stages.cpp`)

| Stage | Location | Key points |
| ---- | ---- | ---- |
| plan | :215-245 | `seq = count_prefixed_tags + 1`; records the HEAD sha; creates `assets/`, `manifests/` |
| build / package | :247/:257 | reuses the §5/§6 logic |
| sign(binary) | :272-324 | calls `scripts/sign_macos.sh` / `notarize_macos.sh` / `sign_windows.ps1`; **failure only warns, never blocks** (tiered degradation echoed honestly, never faked as green) |
| manifest | :326+ | `usable_python()` + `scripts/gen_release_manifest.py` producing payload + envelope |
| sign(manifest) | :355-380 | fns-sign Ed25519 |
| verify | :383-421 | **unsigned manifest (zero envelopes) = hard stop, no upload**; public-key re-verification + version consistency |
| upload | :424-465 | pass the gate first, then create the draft + upload; **asset equality trusts only the server-side digest**: same name + same digest = skip, same name + different content = stop and do not overwrite (protects a half-finished release from being erased); 404 distinguished from errors |
| tag / publish | :467/:485 | `push_tag` → `gh_publish` |

Read-only side (`release.cpp`): `release_dry_run` (:41-105, prints the stage chain + probe results, **zero write operations**), `release_status` (:112-241, re-checks live tag/Release/assets/envelope signatures/version, anomalies flagged red; the Gitee column is reserved).

## 8. Supporting tools

- **fns-sign** (`tools/sign/src/main.cpp`, target :356-359): `sign --manifest --key <128hex> --out` writes the envelope `{"payload":base64,"signature":base64}` (:86-95); `verify --manifest --envelope --key <64|128hex>` (:98-131). No keygen.
- **e2e_guard** (`tools/e2e_guard/main.cpp`): prerequisite guard for Windows GUI e2e — when a real interactive desktop exists (`ProcessIdToSessionId` + `WinSta0` + WTS Active) it passes the child's exit code through; otherwise prints the reason and exits **77**, which combined with CTest `SKIP_RETURN_CODE 77` makes the test gray rather than red; escape hatch `FNS_E2E_ALLOW_HEADLESS=1|true|yes`.
