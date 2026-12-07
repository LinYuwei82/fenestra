# 08 自动更新器（updater/，v2）

> **v2 重建（2026-12-07 · WP-7 重写本页）**：`fns_updater` 参照 electron-updater 的**形态**从零重建（信任根一格不动），第一版范围＝清单 feed＋事件流＋自动下载/待装＋多产物；不做块级增量、不做 provider 生态。方案与逐档验收：`docs/updater-v2-rebuild-plan.md`。v1 原件整体归档为 `updater-back/`（开关 `FENESTRA_ENABLE_UPDATER_BACK`，默认 OFF，见 §7）。

> 可选模块：默认**不编译**，`-DFENESTRA_ENABLE_UPDATER=ON`（`CMakeLists.txt:378`）产出静态库 `fns_updater`（源 :381-401，包含目录 :403，链 `fns_crypto` + `fns_http` :404，Windows 另链 `version` lib）。布局：`updater/include/fns/updater/*.h` + `updater/src/*.cpp` + `updater/tests/`；`fns-sign` 独立门 :544（**硬依赖** `fns_updater`）。Ed25519 仍走 vendored TweetNaCl（`crypto/third_party/tweetnacl/`，`fns_crypto` 目标）。

## 1. 设计不变式

1. **信任根顺序硬性**（`updater/include/fns/updater/updater.h:19-21`）：取清单 → 解信封 → **对 payload 原始字节**验签 → 读身份 → profile 解析 → 渠道 → 游标判定 → 仅在允许时推进游标。hash/size 校验不暴露为公开 API，只是编排内部步骤。
2. **profile 永不见未验签字节**；验签先于任何字段生效。
3. **清单来源与信任根解耦**：`FeedSource`（`feed.h:15-27`）只取回文本，HTTP 与固定文本走同一条代码路径；因此"注入信封必被拒"的用例与真机同路径。
4. 无外部密码学/网络依赖：网络复用 kernel 的 `fns_http`（WinHTTP / NSURLSession / libcurl，缺失降级 `UnsupportedPlatform`，见 [04 §6](04-platform-layer.md)）。
5. **验签失败与摘要不符永不产生半成品文件**；写盘一律 `.tmp` + 原子改判。

## 2. 清单契约（单份 feed，新谱系）

- 一份 `manifest-feed.json` 承载**全平台全部产物**（WP-6 已切，旧的每平台两份形态作废）。
- 外层 `SignedEnvelope{payload(b64), signature(b64), key_id?}` → `DecodedEnvelope{payload_json, signature, key_id}`。
- 身份判据（`manifest.h`）：`schema == 2` **且** `format == "fns-v2"`；`product` 可缺＝通用 feed，客户端 `UpdaterOptions::product` 只收窄。任一不符即 `UnsupportedSchema`——**v1 谱系（schema=1）被新模块明确拒绝**。
- 载荷字段：`version`（必填，恰三段）、`release_seq`（必填，`0` 禁用＝本地未发版哨兵）、`channel?`（缺省＝`stable`；显式给值只接受 `stable`／`beta` 两个字面串，其余＝`InvalidManifest`，`channel.cpp:5-13`）、`releaseNotes?`（可空，落到 `UpdateInfo::notes`；**没有 `notes` 别名**，生成端同源写 `releaseNotes`，`scripts/gen_release_manifest.py:308`）、`files[]`（必填非空）。
- `Artifact{url, digest_b64, size, platform, arch}`：`sha512`（base64）**必填**且解码后**恰 64 字节**（不是 hex）；`size` 可缺；`platform` 可缺＝通用兜底。
- `select_artifact`（`manifest.cpp:213-232`）：**同平台多产物时取第一个命中**，无平台标记项仅在全表无平台命中时作兜底——故 `files[]` 顺序是契约（安装器在前，见 `scripts/gen_release_manifest.py` 的 `INSTALLER_SUFFIXES`）。
- `UpdateInfo{version, release_seq, channel, notes, artifacts}`。
- 密钥：`Keyring`（登记即校验，**无"空 keyring 回退单钥"**）、`KeyPurpose{Manifest, Appcast}`、`SigningKey{key_id, purpose, public_key_hex}`。

## 3. 分层与公开 API

- **底座**（无状态、可单测）：`error.h`（含 `None` 共 24 值 + `to_string` + 4 码的 `error_detail`）、`version.h`（恰三段、不 trim、无 `v` 前缀）、`channel.h`、`manifest.{h,cpp}`、`keyring.{h,cpp}`、`state.{h,cpp}`、`http.{h,cpp}`、`feed.{h,cpp}`、`download.{h,cpp}`、`apply*.{h,cpp}`。
- **编排**：`AutoUpdater`（`updater.h:22-54`）＝`check_for_updates()` → `std::expected<std::optional<UpdateInfo>, UpdateError>`、`download_update(info, platform?, arch?, on_progress?, stop_token?)`、`downloader()`；构造可注入 `HttpClient`／`ReleaseStateStore`／`ManifestProfile`／`FeedSource`。
- **调度**：`UpdaterService` + `ServiceOptions`（`service.h:29-121`）。
- **事件流**（`events.h:16-107`）：8 种 kind（`checking` / `up-to-date` / `available` / `download-progress` / `downloaded` / `applying` / `applied` / `error`）、`UpdateEvent{kind, info, received, total, error, package}`、`UpdateEventBus` 与 RAII `Subscription`——发射在锁外、退订幂等、订阅者异常向上抛。
- 命名空间与 v1 归档隔离：v2 用 `fns::updater`，v1 用 `fns::updater_back`。

## 4. 下载、断点续传与推进语义

- `UpdateDownloader`（`download.h:35-55`）产出 `DownloadResult{path, bytes, digest}`；`partial_path()` 为续传中间态；已知总大小时**终态进度只在摘要与落盘都成功之后出现**（防"100% 但失败"）。
- 默认重试 `kMaxAttempts = 2`（`download.cpp:23`），仅针对 `Network/HttpStatus` 类错误；取消返回 `Cancelled` 且不留半成品。
- **续传四类触发一律回退全量重下**（WP-4 裁决 B）：服务端不支持 Range／本地 `.part` 与清单摘要不匹配／远端尺寸变化／已下字节数不合法。逐格落点表见重建方案 §14。
- 游标按 **`product + format + channel`** 三元组分键（`state.h:20-70`，v2 新格式），`ReleaseCursor{seq, version}`、`ReplayVerdict{Accept, AlreadySeen, Rejected}`、`judge_release(...)`、`CursorVersionMissing`、`write_file_atomic`。
- HTTP 面：`StreamRequest` + `on_head`（每跳一次，最后一次对应真正交付体的响应，`http.h:45-49`）、**2xx 交付门**（含 206；非 2xx 一个块都不交付，直接 `HttpStatus`；网络类错误原样透传，不改写成状态码错误）；重定向上限 20 跳由本模块传给底层（`http_system.cpp:14`）。**v2 模块自身不设超时**：连接／收发用的是底层 `fns_http` 未显式 `timeout_ms` 时的默认（WinHTTP resolve/connect/send 15s＋接收 30s，`src/platform/http/http_winhttp.cpp:264-266`；curl 30s，`http_curl.cpp:195`；NSURLSession 请求 30s＋资源再 +15s，`http_apple.mm:225-230`）。

## 5. 安装策略三档与待装标记

- `InstallPolicy`（`config.h:16-20`，`UpdaterOptions::install_policy` 默认 **`DeferredAtStartup`**）：
  1. `DeferredAtStartup`——退出只落待装标记，下次启动装完再拉起；**三平台一致可承诺**。
  2. `ImmediateOnQuit`——退出瞬间调用 `apply`，失败回退"下次启动再装"；Windows／macOS 适用。
  3. `RelaunchNow`——下载完立刻交换并重启；仅 Windows 可承诺，**非 Windows 返回 `ApplyUnsupported`**（不是静默 no-op）。
- 待装标记（`install.h:21-55`）：`PendingInstall{package, version, sha512_b64}`、`pending_install_path`、write/read/clear、`verify_package_digest`、`DeferredInstallOutcome{installed, path}`；`install_pending_at_startup(dir, strategy, relaunch_exe?, relaunch_argv?)` 的**硬性顺序**＝读标记 → 复算摘要 → `pre_apply`/`apply` → 成功才清标记。
- 四个内置策略（`apply.h:20-81`）：NSIS 静默安装 + 安装后版本回读、绿色便携树整树替换、macOS `.app` 目录交换（`ditto` 保留签名资源）、Linux AppImage 原地替换。**无默认派发重载**＝调用方必须显式选策略（裁决 A）。`NsisOptions{silent_args="/S", installed_path, installed_exe, expected_version, wait_timeout, runner, version_probe}`。
- `pre_apply` 在交换前做可取消的确认/保存，返回 false → `Cancelled`；DEB/RPM 明确走系统包管理器，框架不负责。
- 内部实现拆在 `apply_detail.h`／`apply.cpp`／`apply_win.cpp`／`apply_verify.cpp`（M-A…M-E 场景）：PE 探测＝MZ + `PE\0` + Machine ∈ {I386, AMD64, ARM64}，默认版本回读走 `VS_VERSION_INFO` 的 FileVersion 三段。
- `relaunch(exe, argv)`：POSIX `execv` 替换进程 / Windows `CreateProcessW` + `ExitProcess(0)`；**成功不返回，返回即失败**（`updater/src/apply.cpp:374`，execv 见 :404、CreateProcessW／ExitProcess 见 :385/:392，不继承句柄的注释见 :384）；前置先 `Runtime::release_single_instance()`（内核契约原文 `include/fns/kernel/runtime.h:135-139`）。

## 6. 调度器与发布链

- `UpdaterService`：`poll_interval == 0 ⇒ start() 返回 false`（默认 OFF）；`tick()` / `check_in_flight()` 单飞 / `start()` / `stop()` / `next_delay(轮次)` / `consecutive_failures()` / `reset_failures()`；退避 `retry_backoff_base=60s` → `max_backoff=3600s` + `jitter_seed` + `suppress_repeat_errors`；策略为空时 `quit_and_install` 报 `ApplyUnsupported`。
- Q2 默认值：`auto_download=false`、`poll_interval=0`——**翻默认必另笔且晚于实机验收**。
- 发布链（WP-6）：`scripts/gen_release_manifest.py` 只出 v2 谱系（单一 payload/feed 文件对、`--assets/--out-dir/--version/--release-seq/--channel/--base-url/--notes/--product/--key-id/--signer/--from-latest-yml`、`INSTALLER_SUFFIXES` 排序、cp1252 码页下重配 UTF-8 stdout、非编排模式的 `[notice]` 走 stderr）；游标由 `ReleaseStateStore::commit(key, cursor)` 落盘（`state.h:49-61`，键 `CursorKey{product, format, channel}`），**方法名不是 v1 的 `commit_seq`**（笔 `70f506a` 把诊断串改回真名）；Linux AppImage 策略经 `APPIMAGE` 环境变量定位自身再原地替换（`apply.cpp:327-359`），变量缺失＝`ApplyUnsupported`——清单既不提供、模块也不拼 AppImage 文件名。
- CI 覆盖面（实测锚点）：`ci.yml` **没有 `workflow_dispatch` 触发**（只 push main ＋ pull_request，`ci.yml:6-9`）。v2＋备用档＋签名三档同树的常规点只有 `ci.yml:41-48` 的 windows `build-pack`（`:46`）；`ci.yml:125-133` 的 unix 矩阵只开 v2＋SIGN；发布链三平台任务各开三档（`release.yml:139`/`:252`/`:333`）；`build-sign` 只开 v2＋SIGN（`release.yml:481-482`）。
- v1 归档的三平台全跑入口＝独立流水线 `updater-back-nightly.yml`（cron `23 4 * * *` ＋ dispatch `build_config`，矩阵 ubuntu-24.04／macos-latest／windows-2022，只开 `-DFENESTRA_ENABLE_UPDATER_BACK=ON`，`:46-50`），带「套件真跑过」的非空守卫（`:74-82` grep `updater_back`／`keyring_back`）。
- 清单生成／验签只在 `publish` 任务（ubuntu-24.04，`release.yml:363/374`，脚本调用 `:495`）＝**CI 里没有在 Windows 上生成 v2 清单的步骤**；Windows 侧的发布链契约靠本机用例 `release_chain_v2`（`CMakeLists.txt:565-578`，探测不到 python3／python 时该用例不注册，`:563` 给出显式警告）＋ windows `build-pack` 的编译／ctest 面，真机未验。

## 7. 备用档 v1（`updater-back/`）与真机证据

- 归档＝整体重命名，源码树与全部用例**原样保留**：`updater-back/include/fns/updater_back/*.h` + `updater-back/src/*.cpp` + `updater-back/tests/`，命名空间 `fns::updater_back`。带 `_back` 的 ctest 名＝**11 项（macOS／Linux）／12 项（Windows）**：`updater_back` / `apply_back` / `pe_detect_back` / `nsis_verify_back` / `http_back` / `http_body_back` / `http_stream_back` / `sign_back` / `channel_back` / `keyring_back` ＋ e2e 档 `e2e_update_back`（`CMakeLists.txt:1689-1691`，随 BACK 门注册），Windows 另加 `relaunch_win_back`（`:314-318`）。
- 回退姿势：关 `FENESTRA_ENABLE_UPDATER`、开 `FENESTRA_ENABLE_UPDATER_BACK`（重建方案 §11.1 第 4 条；两 target 在缓冲期同编译）。
- v1 契约要点（仅供回退时查阅）：`UpdateConfig{manifest_url, public_key_hex, current_version, state_file, channel, keyring, profile, state_store}`、`Updater{check_now, download_now, download_async}`（手动触发、无后台轮询）、payload `schema=1` 单产物（`url` + `sha256` hex）、`apply_update(path, strategy)` 及**已废弃**的单参重载、`examples/update_smoke/` 仍链 `fns_updater_back`。
- 真机证据（v1 时代，仍有效）：`docs/evidence/updater-win-apply-20261204`、`relaunch-20261204`。**v2 能力按"未验证"起账**，逐条补真机才升档（见重建方案 §12～§18 各档台账）。

## 8. 勘误（2026-12-07）

1. 本页旧版 §5 称"安装后校验读注册表 HKCU `InstallLocation/DisplayVersion`——与 `packaging/fenestra.nsi` 写的键即契约"，**不属实**：v1/v2 的 NSIS 校验都通过 `version_probe`（默认 `VS_VERSION_INFO` 的 FileVersion）读安装后 exe，`updater-back/src/apply_verify.cpp` 与 `apply_win.cpp` 中 0 处注册表访问；`packaging/fenestra.nsi:24,40-42` 那几行是**安装器自己写的卸载元数据**，更新器从不读取。
2. v2 的 `CursorVersionMissing` 诊断串曾写「在 `commit_seq` 时一并写入」（`commit_seq` 是 v1 归档的方法名，v2 为 `ReleaseStateStore::commit`）——已随码笔 `70f506a` 改正；跨档查阅 v1 资料时注意这两个名字分属两套接口。
