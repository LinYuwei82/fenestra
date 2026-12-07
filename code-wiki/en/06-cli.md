# 06 fns Engineering CLI (tools/cli)

> Target `fns_cli`, output name `fns` (`CMakeLists.txt:86-114`): 19 source files (`release_trust.cpp` added by WP-11, `CMakeLists.txt:102`), links `fns_cmdgen` + `fns_icon`, plus `ws2_32` on Windows. Entry `src/main.cpp` routes; shared pieces in `cli_common.{h,cpp}` (fail/env/minimal JSON/`git_no_prompt_prefix`/`.gitignore` coverage detection etc., `cli_common.h:10-48`) and the process wrapper `proc.{h,cpp}`.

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
| `fns release --dir <app> [--dry-run \| --yes \| status]` | `release.cpp:320-347` | see §7 |

The global compression switch `--compress=zstd|none` / `--no-compress` only applies to `embed|build|dev` (`main.cpp:350-376`). `print_usage` (`main.cpp:315-337`) is the source of truth for the command-surface wording.

## 2. Template system

- Full template name set (`templates.cpp:327-333`): `plain, vue, react, vanilla-ts, vue-ts, react-ts, svelte, solid`; validated by `is_known_template`.
- Three base templates (raw-string contents): `templates.cpp:19-280` (plain/vue/react index/script/style/package.json), file lists `kPlainFiles/kVueFiles/kReactFiles` (:281-305), the template-switch cleanup list includes `src/App.svelte`, `src/main.jsx|ts|tsx` (:314).
- Extra templates: `templates_extra.cpp:13-415` (vanilla-ts/vue-ts/react-ts/svelte/solid) + `write_extra_template`.
- Shared pieces `templates_common.{h,cpp}`: `TemplateFile`, `slugify`, `write_text`, `write_files` (substitutes the `@NAME@/@SLUG@/@FNS_CLIENT_VERSION@` placeholders, :79-92), `client_dependency_version() = "^" + fns::kernel::kVersionString` (:73-77, npm package version tracks the framework), `make_vite_config` (hardcodes `server.host="127.0.0.1"`, :94-100).
- C++ project skeleton `templates_project.cpp`: `kCommandsHeader/kCommandsSource/kProjectMainTemplate/kProjectCMakeTemplate/kProjectTomlTemplate` (the Fenestra.toml sample is commented out by default, secret-placement guidance :161 plus the `trust_tier` sample :160); `scaffold_project` (:166-177), `scaffold_commands` (:179-195, registry into `generated/`, TS bindings into `frontend/src/generated`).

## 3. embed asset format (`embed.cpp`)

1. `collect_assets` recurses + **sorts for reproducibility** (:54-78).
2. `compress_zstd` (:100-121, checksum enabled); `store_asset` falls back to storing raw bytes when compression made the asset bigger (:123-132).
3. Generates C++ (:155-185): one `kFileN[]` byte array per asset + `kFileNStored/kFileNOriginal` constants; `kManifest[]` holds `fns::kernel::AssetEntry{logical, ptr, stored, original, AssetCompression::Zstd|None}`.
4. Compile-time guardrail (:188-193): Zstd entries present but `FENESTRA_HAS_ZSTD` undefined → `#error` (prevents "compressed at embed time, never decompressed at runtime, everything 404s").
5. Entry point `make_embedded_assets()` (:195-199) → wired into the app via `config.asset_provider`.

## 4. icon (`icon.cpp`)

One source image (PNG/JPEG, decoded with stb) yields three sets: `kIcoSizes={16,24,32,48,64,128,256}`, `kIcnsSizes={16..1024}`, `kPngSizes={16..1024}` (:22-24); hand-written ICO container (PNG payloads, :111-137) + hand-written ICNS container (type mapping :142, container :164-181) + PNG set (:228); outputs `icon.ico`/`icon.icns`/`png/icon-<size>.png`. Image decoding depends on the `fns_icon` target (vendored stb, warnings suppressed, `CMakeLists.txt:117-126`).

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

> Dated re-verification (2026-12-07 · WP-11): the line numbers below were re-measured against the current tree and corrected in place. Two causes — (1) "manifest signing + verification" moved out of `release_stages.cpp` into its own TU `release_trust.cpp` (497 → 396+212; the file was split rather than relaxing the 500-line gate); (2) `CMakeLists.txt:102` therefore gained one line, so **every older CMake anchor after that point shifts +2**. The historical numbers stay in the `docs/catchup-release-chain.md` §11 ledger as an archive; this section does not overwrite them.

### 7.1 Configuration model `release_config.{h,cpp}`

`ReleaseConfig{targets, channel, secret_key_ref, public_key(64hex), github_repo, tag_prefix="v", notarize_profile, notes_file, version, trust_tier}` (struct at `release_config.h:12-30`; `trust_tier` :26, predicate `keyless()` :29), from the `Fenestra.toml [release]` section. Private-key references **accept only the `env:VAR` (value = path) and `file:PATH` prefix whitelist**; `SecretRefState{kFileOk,kBadRef,kMissing,kInRepo}` — a reference inside the project directory not covered by `.gitignore` = **in-repo detection, run refused**. `resolve_github_repo` resolves the remote.

**The three `trust_tier` states**: absent/`high` = the signing tier, key material hard-required; `simple` with no reference = **keyless**; `simple` with a reference = no downgrade, still the signing tier. The tier string is case-sensitive and an invalid value stops immediately (`release_config.cpp:319-321`). Both keyless allowances are "this tier does not use that material", not a relaxed check: `public_key` may stay empty (:326-335) and the private-key reference probe is skipped entirely (:341-350).

### 7.2 Secrets and remotes

- `release_secret.{h,cpp}`: `SecretKeyFile` RAII — materialized during signing as a **0600 random-named** hex file in the system temp dir, deleted at stage end (`release_secret.h:13-30`); `resolve_signer` order `FNS_SIGN_PATH` → next to fns → PATH.
- `release_remote.{h,cpp}`: `RemoteAsset` :12, `gh_release_view` :24, `local_sha256` :28, `gh_upload_asset` :31, `gh_create_draft` :35, `gh_publish` :41, `tag_on_remote` (tri-state: yes/no/unknown) :45, `push_tag` :48, `count_prefixed_tags` :52.

### 7.3 State machine and gates `release_pipeline.cpp`

- `load_release_state` :155 / `save_release_state` :173 read and write `.fns-release/<version>/state.json` (`{"version","tag","seq","sha","done":[...]}`); `ReleaseState::has` :146 — **completed stages auto-skip, resuming from the breakpoint** (there is no `--only`).
- `gate_allows` :196: `--yes` passes through; **a non-interactive terminal without an explicit `--yes` always stops** (the interaction gate before writing to remotes).
- `assemble` :58-142 preflight: fns-sign/gh/scripts directory/secret reference/tag consistency. Keyless forks here: the decision `const bool keyless` :97, **only the signing fields make a missing fns-sign fatal** (`if (ctx.signer.empty() && !keyless)` :99), while the gh :103 and scripts :107 gates are not relaxed for any tier, and the keyless echo :114.
- `release_execute` :220-263 step order (:232-246):

  ```
  plan → build → package → sign(binary)(non-blocking) → manifest → sign(manifest)
       → verify → upload-assets → tag → publish-release → status
  ```

### 7.4 Stages (`release_stages.cpp`)

| Stage | Location | Key points |
| ---- | ---- | ---- |
| plan | :181 | `seq = count_prefixed_tags + 1`; records the HEAD sha; creates `assets/`, `manifests/` |
| build / package | :215 / :225 | reuses the §5/§6 logic |
| sign(binary) | :240 | calls `scripts/sign_macos.sh` / `notarize_macos.sh` / `sign_windows.ps1`; **failure only warns, never blocks** (tiered degradation echoed honestly, never faked as green) |
| manifest | :297 | `usable_python()` + `scripts/gen_release_manifest.py` producing the payload (`sign(manifest)` / `verify` moved to §7.5) |
| upload | :326 | pass the gate first, then create the draft + upload; **asset equality trusts only the server-side digest**: same name + same digest = skip, same name + different content = stop and do not overwrite (protects a half-finished release from being erased); 404 distinguished from errors |
| tag / publish | :369 / :387 | `push_tag` → `gh_publish` |

### 7.5 The manifest-trust slot (`release_trust.cpp`, split out by WP-11)

One TU for the single question "is this manifest trustworthy", holding both tiers:

- `urls_all_https` :24 — every `"url"` in a bare manifest must be `https://` (the value read = the first quoted string after the key). An http artifact URL stops the chain here instead of leaving a guaranteed-red client to production.
- `verify_keyless` :60 — checks three verifiable facts: the payload exists, **a leftover envelope in the directory is red** (:67, the two tiers cannot borrow each other's lane), and the manifest `version` matches the tag. The verdict prints as a **yellow column**, because a bare manifest carries no authorship evidence — none of those three facts is a signature.
- Enumeration: `manifest_payloads_of` :97, `manifest_envelopes_of` :108, `manifest_envelope_for` :120.
- `stage_sign_manifest` :131 — with a key = §5.2 materialize → `fns-sign sign` → delete immediately, never degradable; the keyless branch :132-139 produces no envelope by design and prints an honest "skipped" before continuing.
- `stage_verify` :169 — with a key = the unsigned-no-upload assertion (zero envelopes = hard stop) + local public-key re-verification + version consistency; keyless = `verify_keyless`, and a residual envelope is still red.

Read-only side (`release.cpp`): `release_dry_run` (:41-124, prints the stage chain + probe results + tier echo :53 and the fns-sign echo :65, **zero write operations**), `payload_names_of` :133 and `status_payload_versions` :147 (bare-manifest version read-back), `release_status` (:179-318, re-checks live tag/Release/assets/envelope signatures/version, anomalies flagged red; the keyless branch :238 re-checks the three bare-manifest facts instead; the Gitee column is reserved). `command_release` :320-347.

## 8. Supporting tools

- **fns-sign** (`tools/sign/src/main.cpp`, 267 lines; the target is `add_executable(fns-sign` at `CMakeLists.txt:593`, its own gate block :586-597 = option :586 / `if` :587 / `endif` :597): `sign --manifest --key <128hex> --out [--key-id]` writes the envelope `{"payload":base64,"signature":base64[,"key_id"]}` (:135-143; the signed bytes are the raw payload, trailing newline included); `verify --manifest --envelope --key <64|128hex>` (dispatch :250 / :257). No keygen.
- **e2e_guard** (`tools/e2e_guard/main.cpp`): prerequisite guard for Windows GUI e2e — when a real interactive desktop exists (`ProcessIdToSessionId` + `WinSta0` + WTS Active) it passes the child's exit code through; otherwise prints the reason and exits **77**, which combined with CTest `SKIP_RETURN_CODE 77` makes the test gray rather than red; escape hatch `FNS_E2E_ALLOW_HEADLESS=1|true|yes`.
