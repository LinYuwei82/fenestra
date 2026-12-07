# 10 构建系统与依赖（根 CMakeLists.txt / CMakePresets）

> 根 `CMakeLists.txt` 2020 行，是全部目标、依赖探测、install/CPack 规则的唯一真源；无子目录 CMakeLists（tests/examples 也统一在根文件注册）。`CMakePresets.json` 提供与 CI 对齐的 `ci-linux / ci-windows / ci-macos / ci-windows-pack` 预设。

## 1. 全局设置

- `cmake_minimum_required 3.28`、C++23、MSVC `/utf-8`（`CMakeLists.txt:1-11`）。
- 告警即错误 `fns_apply_warnings()`（:14-20）：MSVC `/W4 /WX /permissive-`；其他 `-Wall -Wextra -Werror`。
- **可复现构建** `FENESTRA_REPRODUCIBLE=ON`（:25-45）：MSVC `/Brepro`（编译+链接）；GCC/Clang `-ffile-prefix-map/-fdebug-prefix-map/-fmacro-prefix-map`；非 Apple UNIX 加 `-Wl,--build-id=sha1`；回显 `SOURCE_DATE_EPOCH`（CI 固定为提交时间）。

## 2. Option 全表

| Option | 行 | 默认 | 说明 |
| ---- | ---- | ---- | ---- |
| `FENESTRA_REPRODUCIBLE` | 25 | ON | 见上 |
| `FENESTRA_BUILD_TESTS` | 134/136 | 顶层 ON / 作子项目 OFF | 测试与 fuzz replay 目标总开关 |
| `FENESTRA_ENABLE_FUZZING` | 182 | OFF | libFuzzer 目标；非 Clang 直接 `FATAL_ERROR`（:185-186，块 :182-199） |
| `FENESTRA_ENABLE_BENCH` | 202 | OFF | `fns_bench`（:202-210） |
| `FENESTRA_ENABLE_UPDATER` | 380 | OFF | **v2 更新模块** `fns_updater` + 其 25 项 ctest（单元 24：:428-578；契约 `release_chain_v2`：:612，块 :601-620）（2026-12-07·WP-11 后重测） |
| `FENESTRA_ENABLE_UPDATER_BACK` | 252 | OFF | v1 归档 `fns_updater_back` + 其测试（:253-374）；两门**可同开**（目标名/命名空间/ctest 名互不重名） |
| `FENESTRA_ENABLE_SIGN` | 586 | OFF | `fns-sign` 清单签名 CLI（`add_executable` :593，块 :586-597）；**硬依赖 v2**：只开 SIGN 不开 UPDATER＝`FATAL_ERROR`（:588-592） |
| `FENESTRA_ENABLE_ZSTD` | 753 | ON | 探测 zstd → `fns_zstd` INTERFACE + `FENESTRA_HAS_ZSTD=1`（PUBLIC 传 `fns_kernel`、链入 `fns_cli`，:753-774） |
| `FENESTRA_ENABLE_SQLITE` | 777 | OFF | `find_package(SQLite3 QUIET)` → `FNS_HAS_SQLITE=1`（`Database` 接口，缺失优雅降级） |
| `FENESTRA_ENABLE_ACCEPTANCE_TESTS` | 1821 | ON（仅 Windows 生效） | `acceptance_windows` CTest |
| `FENESTRA_ENABLE_INSTALL` | 1945 | ON | install 规则 |
| `FENESTRA_ENABLE_MSI` | 1946 | OFF | CPack WIX（固定 `CPACK_WIX_UPGRADE_GUID`） |
| `FENESTRA_ENABLE_DEB` | 1947 | OFF | CPack DEB（`DEB-DEFAULT` + `SHLIBDEPS`） |
| `FENESTRA_ENABLE_APPIMAGE` | 1948 | OFF | `find_program(FNS_LINUXDEPLOY)` + custom target `appimage`（无 FUSE 可 `APPIMAGE_EXTRACT_AND_RUN=1`，:1952-1971） |

## 3. 目标全表

| 目标 | 行 | 内容 |
| ---- | ---- | ---- |
| `fns_ipc` | 48-53 | 库：`frame_codec.cpp` + `base64.cpp` |
| `fns_crypto` | 60-66 | TweetNaCl + `sha512.cpp` + `signature_tweetnacl.cpp` + randombytes |
| `fns_cmdgen` / `fns-gen` | 69-79 / 81-83 | 生成器库 / 独立 CLI 可执行 |
| `fns_cli`（输出名 **`fns`**） | 86-114 | 19 源文件；链 `fns_cmdgen`+`fns_icon`；Win `ws2_32` |
| `fns_icon` | 117-126 | vendored stb 图像（告警抑制） |
| `fns_http` | 241-247 | 按平台编译单文件后端（后端选择 :215-239，见 [04 §6](04-platform-layer.md)） |
| `fns_updater_back` | 254-277 | 链 `fns_crypto`+`fns_http`（:272）；Win 另链 `version`（:276） |
| `fns_updater`（**v2**） | 382-419 | 链 `fns_crypto`+`fns_http`（:411）；Win 另链 `version wintrust`（:415）、Apple `Security`／`CoreFoundation`（:418），装后版本回读 |
| `fns-sign` | 593-596 | Ed25519 清单签名 CLI（复用 v2 的 base64／信封解码，:588-592 是硬依赖门） |
| `fns_kernel` | 638-737 | 核心库；PUBLIC 链 `fns_ipc`+`fns_http`，PRIVATE `fns_crypto`/`dl`（:718）；Win `advapi32 dbghelp`；Apple CoreGraphics；XRandR pkg-config（缺失 `FNS_NO_X11=1`） |
| `fns_plugin_host` | 741-749 | 宿主进程可执行（+`shell32`） |
| `fns_zstd` | 761 | INTERFACE |
| `fns_generated_demo` | 792-798 | 生成物演示库 |
| `fns_platform_null` | 803 | 恒构建 |
| `fns_platform_win32` | 814-834 | `if(WIN32)`；链 `WebView2Loader.dll.lib/ole32/oleaut32`（:832-833）；alias `fns_platform`（:853） |
| `fns_platform_cocoa` | 862-894 | `elseif(APPLE)`；多数 `.mm` 强制 `-fobjc-arc`；链 Cocoa/WebKit/Security/CoreServices/ApplicationServices/UTType/ServiceManagement；alias :894 |
| `fns_platform_x11` | 963-998 | Linux 真后端（`FNS_X11_REAL=1`）或 stub `x11_platform.cpp`（:992）；alias :998 |
| `fns_frame_fuzz_replay` | 157-163 | `tests/fuzz/fuzz_harness.cpp` + `fuzz_replay_main.cpp`（链 `fns_ipc fns_cmdgen`） |
| `fns_frame_fuzz` | 190-197 | `-fsanitize=fuzzer,address` |
| `fns_bench` | 204-210 | 基准可执行 |
| e2e_guard | 1665-1667 | Windows 桌面守卫（链 `wtsapi32`） |
| 示例 smoke 目标 | 1587-1641 | `examples/*` |

消费方辅助函数：`fns_copy_webview2_loader`（:837-843，POST_BUILD `copy_if_different` 拷 `WebView2Loader.dll`；`FNS_WEBVIEW2_DIR` 设 `CACHE INTERNAL` 让消费方作用域可见 :812）与 `fns_make_gui_app`（:848-851，`WIN32_EXECUTABLE ON` + `/ENTRY:mainCRTStartup`）——仓库示例与 `fns init` 模板都会调用；手动 `add_subdirectory` 接入的外部工程需自行调用。

## 4. 依赖探测

| 依赖 | 方式 | 失败行为 |
| ---- | ---- | ---- |
| WebView2 SDK | vendored `third_party/webview2/`（头 + x64 loader，BSD-3） | 无需安装；运行时 WebView2 是 Windows 系统依赖 |
| zstd | `find_path(zstd.h)` + `find_library(NAMES zstd zstd_static)`，可 `CMAKE_PREFIX_PATH` 指前缀 | configure 打印告警；`fns embed/build` 默认 zstd 路径**直接硬错**（不静默产未压缩资源，见 [06 §3](06-cli.md) 护栏） |
| GTK3/WebKitGTK | `pkg_check_modules(WEBKITGTK webkit2gtk-4.1)`；`check_include_file_cxx` 在 `webkit/webkit.h` 与 `webkit2/webkit2.h` 间择一（2.44 迁移）；`check_cxx_source_compiles` 逐个探测 `WebKitConsoleMessage` / `WebKitWebProcessTerminationReason` / `webkit_web_view_call_async_javascript_function` → `configure_file(fns_webkit_config.h.in)` | 未装开发包→只编 stub 后端（配置期输出 "X11 backend: stub"），仍可构建 |
| libsecret | pkg-config → `FNS_HAVE_LIBSECRET=1` | 钥匙串降级为不支持 |
| SQLite3 | `find_package(SQLite3 QUIET)` + option | `Database` 优雅降级 |
| libcurl（非 Win/Mac） | pkg-config | 缺失→编 `http_none.cpp` 存根（`UnsupportedPlatform`） |
| xvfb / linuxdeploy / PowerShell | `find_program`（:1656 xvfb、:1670 PowerShell、:1952 linuxdeploy），PS 带绝对路径回退 | 相关测试跳过/灰 |

## 5. install 与 CPack

- `install(TARGETS fns_cli fns_plugin_host fns-sign)` + `include/` + LICENSE + `WebView2Loader.dll`（:1553-1568）。
- `CPACK_PACKAGE_NAME "Fenestra"` / VERSION 0.1.0 / vendor/description/license（:1570-1575）；生成器：ZIP（+可选 WIX）、TGZ、DMG（DragNDrop + `CPACK_DMG_VOLUME_NAME`）、DEB（:1577-1598）。
- NSIS 独立脚本 `packaging/fenestra.nsi`：`makensis -DVERSION -DSTAGE_DIR -DOUT_FILE`；`Unicode true`（:8）且要求 ASCII-only；`InstallDir "$LOCALAPPDATA\Programs\Fenestra"`（:23）+ `InstallDirRegKey`（:24，**安装器自己**用来找回上次安装目录）；`SilentInstall silent`（:25） / `RequestExecutionLevel user`（:26）；:39-43 写 HKCU 卸载元数据。**更新器不读这些注册表键**：NSIS 策略的一切都由调用方显式给出（`NsisOptions{silent_args, installed_path, installed_exe, expected_version, wait_timeout, runner, version_probe}`，`updater/include/fns/updater/apply.h:41-59`），装后校验默认读安装后 exe 的 `VS_VERSION_INFO` FileVersion。

## 6. Vendored 第三方

| 位置 | 内容 | 许可证 |
| ---- | ---- | ---- |
| `third_party/webview2/` | WebView2 SDK x64 最小集（头 + loader） | BSD-3-Clause |
| `crypto/third_party/tweetnacl/` | Ed25519 轻量实现 | 公有领域 |
| stb（`fns_icon`） | 图像解码 | MIT/public domain |

SBOM 由 `scripts/gen_sbom.py` 确定性生成（含许可证文件），CI quality 任务产出。

## 7. 典型配置矩阵

```bash
cmake --preset ci-linux            # 与 CI 对齐（另有 ci-windows / ci-macos / ci-windows-pack）
cmake --build --preset ci-linux

# 常用组合
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release                        # 默认：内核+平台+CLI+宿主
cmake -S . -B build-up -DFENESTRA_ENABLE_UPDATER=ON -DFENESTRA_ENABLE_SIGN=ON              # +v2 更新器（含 fns-sign）
cmake -S . -B build-up-back -DFENESTRA_ENABLE_UPDATER_BACK=ON                              # +v1 归档（回退姿势，不带 v2/SIGN）
cmake -S . -B build-bench -DFENESTRA_ENABLE_BENCH=ON                  # +基准
cmake -S . -B build-fuzz -DFENESTRA_BUILD_TESTS=OFF -DFENESTRA_ENABLE_FUZZING=ON  # +fuzz（需 Clang）
```

工具链版本冻结口径（Windows-2022/MSVC 19.4x、ubuntu-24.04/GCC13、macos-latest/AppleClang、quality 用 ubuntu-26.04 + pip clang-format 21.1.8）见 `README.zh-cn.md`「工具链与可复现构建」与 [12 CI](12-ci-release.md)；升级任一版本视为可复现性变更。
