# 10 Build System and Dependencies (root CMakeLists.txt / CMakePresets)

> The root `CMakeLists.txt` is roughly 1600 lines and is the single source of truth for all targets, dependency probes, and install/CPack rules; there are no subdirectory CMakeLists (tests/examples are also registered in the root file). `CMakePresets.json` provides CI-aligned presets `ci-linux / ci-windows / ci-macos / ci-windows-pack`.

## 1. Global settings

- `cmake_minimum_required 3.28`, C++23, MSVC `/utf-8` (`CMakeLists.txt:1-11`).
- Warnings-as-errors `fns_apply_warnings()` (:14-20): MSVC `/W4 /WX /permissive-`; others `-Wall -Wextra -Werror`.
- **Reproducible builds** `FENESTRA_REPRODUCIBLE=ON` (:25-45): MSVC `/Brepro` (compile+link); GCC/Clang `-ffile-prefix-map/-fdebug-prefix-map/-fmacro-prefix-map`; non-Apple UNIX adds `-Wl,--build-id=sha1`; echoes `SOURCE_DATE_EPOCH` (fixed to the commit time in CI).

## 2. Option master table

| Option | Line | Default | Notes |
| ---- | ---- | ---- | ---- |
| `FENESTRA_REPRODUCIBLE` | 25 | ON | see above |
| `FENESTRA_BUILD_TESTS` | 134/136 | ON at top level / OFF as a subproject | master switch for tests and fuzz replay targets |
| `FENESTRA_ENABLE_FUZZING` | 182 | OFF | libFuzzer targets; non-Clang is a direct `FATAL_ERROR` (:185-186, block :182-199) |
| `FENESTRA_ENABLE_BENCH` | 202 | OFF | `fns_bench` (:202-210) |
| `FENESTRA_ENABLE_UPDATER` | 380 | OFF | **v2 updater module** `fns_updater` plus its 25 ctest cases (24 unit cases :428-578; the `release_chain_v2` contract :612, block :601-620) (re-measured 2026-12-07 after WP-11) |
| `FENESTRA_ENABLE_UPDATER_BACK` | 252 | OFF | v1 archive `fns_updater_back` + its tests (:253-374); both gates **may be ON together** (distinct target names, namespaces and ctest names) |
| `FENESTRA_ENABLE_SIGN` | 586 | OFF | `fns-sign` manifest signer (`add_executable` :593, block :586-597); **hard dependency on v2** — SIGN without UPDATER is a `FATAL_ERROR` (:588-592) |
| `FENESTRA_ENABLE_ZSTD` | 753 | ON | probe zstd -> `fns_zstd` INTERFACE + `FENESTRA_HAS_ZSTD=1` (PUBLIC to `fns_kernel`, linked into `fns_cli`, :753-774) |
| `FENESTRA_ENABLE_SQLITE` | 777 | OFF | `find_package(SQLite3 QUIET)` -> `FNS_HAS_SQLITE=1` (`Database` interface, graceful degradation when missing) |
| `FENESTRA_ENABLE_ACCEPTANCE_TESTS` | 1821 | ON (effective only on Windows) | `acceptance_windows` CTest |
| `FENESTRA_ENABLE_INSTALL` | 1945 | ON | install rules |
| `FENESTRA_ENABLE_MSI` | 1946 | OFF | CPack WIX (fixed `CPACK_WIX_UPGRADE_GUID`) |
| `FENESTRA_ENABLE_DEB` | 1947 | OFF | CPack DEB (`DEB-DEFAULT` + `SHLIBDEPS`) |
| `FENESTRA_ENABLE_APPIMAGE` | 1948 | OFF | `find_program(FNS_LINUXDEPLOY)` + custom target `appimage` (without FUSE use `APPIMAGE_EXTRACT_AND_RUN=1`, :1952-1971) |

## 3. Target master table

| Target | Line | Contents |
| ---- | ---- | ---- |
| `fns_ipc` | 48-53 | library: `frame_codec.cpp` + `base64.cpp` |
| `fns_crypto` | 60-66 | TweetNaCl + `sha512.cpp` + `signature_tweetnacl.cpp` + randombytes |
| `fns_cmdgen` / `fns-gen` | 69-79 / 81-83 | generator library / standalone CLI executable |
| `fns_cli` (output name **`fns`**) | 86-114 | 19 source files; links `fns_cmdgen`+`fns_icon`; Win `ws2_32` |
| `fns_icon` | 117-126 | vendored stb imaging (warnings suppressed) |
| `fns_http` | 241-247 | compiles a single platform-specific backend (backend selection :215-239, see [04 §6](04-platform-layer.md)) |
| `fns_updater_back` | 254-277 | links `fns_crypto`+`fns_http` (:272); Win also links `version` (:276) |
| `fns_updater` (**v2**) | 382-419 | links `fns_crypto`+`fns_http` (:411); Win also links `version wintrust` (:415), Apple `Security`/`CoreFoundation` (:418), post-install version read-back |
| `fns-sign` | 593-596 | Ed25519 manifest signing CLI (reuses the v2 base64/envelope decoding; the dependency gate is :588-592) |
| `fns_kernel` | 638-737 | core library; PUBLIC links `fns_ipc`+`fns_http`, PRIVATE `fns_crypto`/`dl` (:718); Win `advapi32 dbghelp`; Apple CoreGraphics; XRandR pkg-config (missing -> `FNS_NO_X11=1`) |
| `fns_plugin_host` | 741-749 | host-process executable (+`shell32`) |
| `fns_zstd` | 761 | INTERFACE |
| `fns_generated_demo` | 792-798 | generated-artifact demo library |
| `fns_platform_null` | 803 | always built |
| `fns_platform_win32` | 814-834 | `if(WIN32)`; links `WebView2Loader.dll.lib/ole32/oleaut32` (:832-833); alias `fns_platform` (:853) |
| `fns_platform_cocoa` | 862-894 | `elseif(APPLE)`; most `.mm` force `-fobjc-arc`; links Cocoa/WebKit/Security/CoreServices/ApplicationServices/UTType/ServiceManagement; alias :894 |
| `fns_platform_x11` | 963-998 | Linux real backend (`FNS_X11_REAL=1`) or the stub `x11_platform.cpp` (:992); alias :998 |
| `fns_frame_fuzz_replay` | 157-163 | `tests/fuzz/fuzz_harness.cpp` + `fuzz_replay_main.cpp` (links `fns_ipc fns_cmdgen`) |
| `fns_frame_fuzz` | 190-197 | `-fsanitize=fuzzer,address` |
| `fns_bench` | 204-210 | benchmark executable |
| e2e_guard | 1665-1667 | Windows desktop guard (links `wtsapi32`) |
| example smoke targets | 1587-1641 | `examples/*` |

Consumer helper functions: `fns_copy_webview2_loader` (:837-843, POST_BUILD `copy_if_different` of `WebView2Loader.dll`; `FNS_WEBVIEW2_DIR` set as `CACHE INTERNAL` to be visible in consumer scopes :812) and `fns_make_gui_app` (:848-851, `WIN32_EXECUTABLE ON` + `/ENTRY:mainCRTStartup`) — both repo examples and `fns init` templates call them; external projects hooked in via manual `add_subdirectory` must call them themselves.

## 4. Dependency probes

| Dependency | Method | Behavior on failure |
| ---- | ---- | ---- |
| WebView2 SDK | vendored `third_party/webview2/` (headers + x64 loader, BSD-3) | nothing to install; the WebView2 Runtime is a Windows system dependency |
| zstd | `find_path(zstd.h)` + `find_library(NAMES zstd zstd_static)`, prefix settable via `CMAKE_PREFIX_PATH` | configure prints a warning; `fns embed/build` on the default zstd path **fails hard** (never silently produces uncompressed assets, see the [06 §3](06-cli.md) guardrail) |
| GTK3/WebKitGTK | `pkg_check_modules(WEBKITGTK webkit2gtk-4.1)`; `check_include_file_cxx` picks between `webkit/webkit.h` and `webkit2/webkit2.h` (2.44 migration); `check_cxx_source_compiles` probes `WebKitConsoleMessage` / `WebKitWebProcessTerminationReason` / `webkit_web_view_call_async_javascript_function` one by one → `configure_file(fns_webkit_config.h.in)` | dev packages absent → builds only the stub backend (configure output "X11 backend: stub"), still buildable |
| libsecret | pkg-config → `FNS_HAVE_LIBSECRET=1` | keychain degrades to unsupported |
| SQLite3 | `find_package(SQLite3 QUIET)` + option | `Database` degrades gracefully |
| libcurl (non-Win/Mac) | pkg-config | missing → compiles the `http_none.cpp` stub (`UnsupportedPlatform`) |
| xvfb / linuxdeploy / PowerShell | `find_program` (:1656 xvfb, :1670 PowerShell, :1952 linuxdeploy), PowerShell with an absolute-path fallback | related tests skip/go gray |

## 5. Install and CPack

- `install(TARGETS fns_cli fns_plugin_host fns-sign)` + `include/` + LICENSE + `WebView2Loader.dll` (:1553-1568).
- `CPACK_PACKAGE_NAME "Fenestra"` / VERSION 0.1.0 / vendor/description/license (:1570-1575); generators: ZIP (+optional WIX), TGZ, DMG (DragNDrop + `CPACK_DMG_VOLUME_NAME`), DEB (:1577-1598).
- Standalone NSIS script `packaging/fenestra.nsi`: `makensis -DVERSION -DSTAGE_DIR -DOUT_FILE`; `Unicode true` (:8) and requires ASCII-only; `InstallDir "$LOCALAPPDATA\Programs\Fenestra"` (:23) + `InstallDirRegKey` (:24, the **installer** recovering its own previous install folder); `SilentInstall silent` (:25) / `RequestExecutionLevel user` (:26); :39-43 write HKCU uninstall metadata. **The updater never reads those registry keys**: everything the NSIS strategy needs is supplied explicitly by the caller (`NsisOptions{silent_args, installed_path, installed_exe, expected_version, wait_timeout, runner, version_probe}`, `updater/include/fns/updater/apply.h:41-59`), and post-install verification defaults to the installed executable's `VS_VERSION_INFO` FileVersion.

## 6. Vendored third-party

| Location | Contents | License |
| ---- | ---- | ---- |
| `third_party/webview2/` | minimal WebView2 SDK x64 set (headers + loader) | BSD-3-Clause |
| `crypto/third_party/tweetnacl/` | lightweight Ed25519 implementation | public domain |
| stb (`fns_icon`) | image decoding | MIT/public domain |

The SBOM is generated deterministically by `scripts/gen_sbom.py` (including license files), produced by the CI quality job.

## 7. Typical configure matrix

```bash
cmake --preset ci-linux            # aligned with CI (also ci-windows / ci-macos / ci-windows-pack)
cmake --build --preset ci-linux

# common combinations
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release                        # default: kernel+platform+CLI+host
cmake -S . -B build-up -DFENESTRA_ENABLE_UPDATER=ON -DFENESTRA_ENABLE_SIGN=ON              # + v2 updater (with fns-sign)
cmake -S . -B build-up-back -DFENESTRA_ENABLE_UPDATER_BACK=ON                              # + v1 archive (rollback posture, no v2/SIGN)
cmake -S . -B build-bench -DFENESTRA_ENABLE_BENCH=ON                   # + benchmarks
cmake -S . -B build-fuzz -DFENESTRA_BUILD_TESTS=OFF -DFENESTRA_ENABLE_FUZZING=ON  # + fuzz (needs Clang)
```

Toolchain version freeze policy (Windows-2022/MSVC 19.4x, ubuntu-24.04/GCC13, macos-latest/AppleClang, quality on ubuntu-26.04 + pip clang-format 21.1.8) in the "reproducible builds" chapter of `README.zh-cn.md` (Chinese manual) and [12 CI](12-ci-release.md); upgrading any of these versions counts as a reproducibility change.
