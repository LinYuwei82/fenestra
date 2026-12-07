# 08 自动更新器（updater/，v2）

> **v2 重建（2026-12-07 · WP-7 重写本页，WP-9 加两档信任根）**：`fns_updater` 参照 electron-updater 的**形态**从零重建，第一版范围＝清单 feed＋事件流＋自动下载/待装＋多产物；不做块级增量、不做 provider 生态。**信任根两档**（`SecurityLevel`，默认 `Simple`＝HTTPS＋摘要＋包体操作系统签名，零凭据；`High`＝再加 Ed25519 信封与防重放游标），两档共享同一条判定顺序、带签名的清单一律先验签（§9）。方案与逐档验收：`docs/updater-v2-rebuild-plan.md`。v1 原件整体归档为 `updater-back/`（开关 `FENESTRA_ENABLE_UPDATER_BACK`，默认 OFF，见 §7）。

> 可选模块：默认**不编译**，`-DFENESTRA_ENABLE_UPDATER=ON`（`CMakeLists.txt:380`）产出静态库 `fns_updater`（块 :381-581，`add_library` 源列表 :382-409，包含目录 :410，链 `fns_crypto` + `fns_http` :411，Windows 另链 `version` + `wintrust` :415、macOS 另链 `Security` + `CoreFoundation` :418）。布局：`updater/include/fns/updater/*.h` + `updater/src/*.cpp` + `updater/tests/`；`fns-sign` 独立门 :586-597（option :586／`if` :587／`add_executable` :593／`endif` :597，**硬依赖** `fns_updater`）。Ed25519 仍走 vendored TweetNaCl（`crypto/third_party/tweetnacl/`，`fns_crypto` 目标）。行号为 2026-12-07 · WP-11 后现测，复核手法见 §11。

## 1. 设计不变式

1. **信任根顺序硬性**（`updater/include/fns/updater/updater.h:19-21`）：取清单 → 解信封（**带签名就一律先验签**，两档同规）→ 读身份 → profile 解析 → 渠道 → 游标判定 → 仅在允许时推进游标。Simple 只多接受「外层信封不存在」这一格，且登记了公钥却收到无签名清单仍判 `InvalidEnvelope`（`updater/src/updater.cpp:95-101`）。hash/size 校验不暴露为公开 API，只是编排内部步骤。
2. **profile 永不见未验签字节**；验签先于任何字段生效。
3. **清单来源与信任根解耦**：`FeedSource`（`feed.h:16-34`）只取回文本，HTTP 与固定文本走同一条代码路径；因此"注入信封必被拒"的用例与真机同路径。
4. 无外部密码学/网络依赖：网络复用 kernel 的 `fns_http`（WinHTTP / NSURLSession / libcurl，缺失降级 `UnsupportedPlatform`，见 [04 §6](04-platform-layer.md)）。
5. **验签失败与摘要不符永不产生半成品文件**；下载写 `.partial` 前缀、核对通过后原子改名（`download.cpp:115-122`）。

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

- **底座**（无状态、可单测）：`error.h`（含 `None` 共 27 值 + `to_string` + 7 码的 `error_detail`，新增 `InsecureTransport` / `AuthFailed` / `PackageUntrusted`）、`version.h`（恰三段、不 trim、无 `v` 前缀）、`channel.h`、`manifest.{h,cpp}`、`keyring.{h,cpp}`、`state.{h,cpp}`、`http.{h,cpp}`（`url_is_https` / `compose_request_headers`）、`feed.{h,cpp}`、`download.{h,cpp}`（`DownloadPolicy`）、`pkg_sign.{h,cpp}`、`apply*.{h,cpp}`、`electron_compat.h`（纯别名）。
- **编排**：`AutoUpdater`（`updater.h:22-54`）＝`check_for_updates()` → `std::expected<std::optional<UpdateInfo>, UpdateError>`、`download_update(info, platform?, arch?, on_progress?, stop_token?)`、`downloader()`；构造可注入 `HttpClient`／`ReleaseStateStore`／`ManifestProfile`／`FeedSource`。
- **异步取包面**（`async.{h,cpp}`，WP-12＝91／156 行）：`download_update_async(updater, info, AsyncDownloadOptions)`
  → move-only 句柄 `AsyncDownload{valid, done, cancel, get}`；`AsyncDownloadOptions{platform, arch, on_progress, on_done, bus}`。
  **薄封装而非第二套下载**：工作线程只调 `updater.downloader().download(...)`（`async.cpp:135-136`），重试／Range／
  取消检查点／摘要校验全部沿用 §4；句柄析构＝`request_stop`＋`join`（`async.cpp:65-68`），`get()` 可重复取同一份缓存结果。
- **调度**：`UpdaterService` + `ServiceOptions`（`service.h:29-121`）。
- **事件流**（`events.h:16-107`）：9 种 kind（`checking` / `up-to-date` / `available` / `download-progress` / `downloaded` / `applying` / `applied` / `update-cancelled` / `error`）、`UpdateEvent{kind, info, received, total, error, package}`、`UpdateEventBus` 与 RAII `Subscription`——发射在锁外、退订幂等、订阅者异常向上抛。
- 命名空间与 v1 归档隔离：v2 用 `fns::updater`，v1 用 `fns::updater_back`。

## 4. 下载、断点续传与推进语义

- `UpdateDownloader`（`download.h:35-55`）产出 `DownloadResult{path, bytes, digest}`；`partial_path()` 为续传中间态；已知总大小时**终态进度只在摘要与落盘都成功之后出现**（防"100% 但失败"）。
- 每轮最多两次尝试 `kMaxAttempts = 2`（`download.cpp:24`）：首轮可按盘上前缀发 Range，回退档一律无 Range 全量；取消返回 `Cancelled` 并**保留可用前缀**（这是断点续传的全部意义）。
- **续传四类触发一律回退全量重下**（WP-4 裁决 B）：服务端忽略 Range 回整包 200／206 的 `Content-Range` 回显与盘上前缀或清单 `size` 不符（`download.cpp:247-257`）／416 越界（`:297-305`）／下满后尺寸或摘要不符（`:310-331`）。逐格落点表见重建方案 §14。
- 游标按 **`product + format + channel`** 三元组分键（`state.h:20-70`，v2 新格式），`ReleaseCursor{seq, version}`、`ReplayVerdict{Accept, AlreadySeen, Rejected}`、`judge_release(...)`、`CursorVersionMissing`、`write_file_atomic`。
- HTTP 面：`StreamRequest` + `on_head`（每跳一次，最后一次对应真正交付体的响应，`http.h:45-49`）、**2xx 交付门**（含 206；非 2xx 一个块都不交付，直接 `HttpStatus`；网络类错误原样透传，不改写成状态码错误）；重定向上限 20 跳由本模块传给底层（`http_system.cpp:14`）。**v2 模块自身不设超时**：连接／收发用的是底层 `fns_http` 未显式 `timeout_ms` 时的默认（WinHTTP resolve/connect/send 15s＋接收 30s，`src/platform/http/http_winhttp.cpp:264-266`；curl 30s，`http_curl.cpp:195`；NSURLSession 请求 30s＋资源再 +15s，`http_apple.mm:225-230`）。

## 5. 安装策略三档与待装标记

- `InstallPolicy`（`config.h:24-28`，`UpdaterOptions::install_policy` 默认 **`DeferredAtStartup`**＝electron 的 `onNextLaunch`，别名 `electron::kOnNextLaunch`）：
  1. `DeferredAtStartup`——退出只落待装标记，下次启动装完再拉起；**三平台一致可承诺**。
  2. `ImmediateOnQuit`——退出瞬间调用 `apply`，失败只回错误码（**不自动改记待装标记**，要待装由宿主自己 `write_pending_install`）；Windows／macOS 适用。
  3. `RelaunchNow`——装完立刻交换并重启（`electron::quitAndInstall()` 同形态）；`ServiceOptions::relaunch_exe` 为空一律 **`ApplyUnsupported`**（不是静默 no-op），真机账目前仅 Windows。
- 待装标记（`install.h:21-55`）：`PendingInstall{package, version, sha512_b64}`、`pending_install_path`、write/read/clear、`verify_package_digest`、`DeferredInstallOutcome{installed, path}`；`install_pending_at_startup(dir, strategy, relaunch_exe?, relaunch_argv?)` 的**硬性顺序**＝读标记 → 复算摘要 → `pre_apply`/`apply` → 成功才清标记。
- 四个内置策略（`apply.h:20-81`）：NSIS 静默安装 + 安装后版本回读、绿色便携树整树替换、macOS `.app` 目录交换（`ditto` 保留签名资源）、Linux AppImage 原地替换。**无默认派发重载**＝调用方必须显式选策略（裁决 A）。`NsisOptions{silent_args="/S", installed_path, installed_exe, expected_version, wait_timeout, runner, version_probe}`。
- `pre_apply` 在交换前做可取消的确认/保存，返回 false → `Cancelled`；DEB/RPM 明确走系统包管理器，框架不负责。
- 内部实现拆在 `apply_detail.h`／`apply.cpp`／`apply_win.cpp`／`apply_verify.cpp`（M-A…M-E 场景）：PE 探测＝MZ + `PE\0` + Machine ∈ {I386, AMD64, ARM64}，默认版本回读走 `VS_VERSION_INFO` 的 FileVersion 三段。
- `relaunch(exe, argv)`：POSIX `execv` 替换进程 / Windows `CreateProcessW` + `ExitProcess(0)`；**成功不返回，返回即失败**（`updater/src/apply.cpp:374`，execv 见 :404、CreateProcessW／ExitProcess 见 :385/:392，不继承句柄的注释见 :384）；前置先 `Runtime::release_single_instance()`（内核契约原文 `include/fns/kernel/runtime.h:135-139`）。

## 6. 调度器与发布链

- `UpdaterService`：`poll_interval == 0 ⇒ start() 返回 false`（默认 OFF）；`tick()` / `check_in_flight()` 单飞 / `start()` / `stop()` / `next_delay(轮次)` / `consecutive_failures()` / `reset_failures()`；退避 `retry_backoff_base=60s` → `max_backoff=3600s` + `jitter_seed` + `suppress_repeat_errors`；策略为空时 `quit_and_install` 报 `ApplyUnsupported`。
- Q2 默认值：`auto_download=false`、`poll_interval=0`——**翻默认必另笔且晚于实机验收**；WP-9 的 `security_level` 默认翻到 `Simple` 亦单独成笔（`982cc05`），回退姿势＝改回 `High` 一行。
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

## 9. 两档信任根（WP-9，2026-12-07）

1. **分叉只有一格**：`SecurityLevel`（`config.h:41-45`，默认 `Simple`＝`config.h:64`；翻默认单独成笔 `982cc05`，回退＝把这一行改回 `High`）只决定「无信封」那一格怎么走。带信封两档一律先验签；无信封时 High 判 `InvalidEnvelope`、Simple 接受裸清单——**登记了公钥却收到无签名清单，Simple 也拦**（`updater.cpp:95-101`）。其余判定顺序两档完全共用（§1 不变式 1）。
2. **Simple 的三条证据由一个桥接函数接进下载层**：`make_download_policy`（`updater.cpp:17-26`）仅在 Simple 置 `require_https = true` 与 `trust = RequirePlatformSignature`，High 保持既有下载行为不变。三条＝① 产物地址必须 HTTPS，否则 `InsecureTransport` **且请求根本不发出**（`download.cpp:213`，字段 `download.h:35`）；② SHA-512 摘要逐字节（两档同规，非 Simple 增量）；③ 成品落地前过 `verify_package_trust`（`download.cpp:154`，字段 `download.h:36`），不符＝`PackageUntrusted`。清单地址自己的 HTTPS 门只在 Simple 生效（`updater.cpp:60`，判定用 `url_is_https`，`http.h:46`）；High 不强制 TLS＝内容已被签名钉住，明文只泄露体积不篡改语义。
3. **`pkg_sign` 判定表（真源 `pkg_sign.h:18-66`）**：放行集＝`Trusted ∪ Unsupported`（`package_trust_allowed`，:46-48），`AdHoc`／`Unsigned`／`Untrusted` 一律拒绝——**ad-hoc 自签不放行**。`Unsupported` 放行不是让步而是「该形态无此证据」，故文档不得宣称「Simple 全平台校验包签名」。三平台实现分叉在 `pkg_sign.cpp` 的 `code_bearing`＋`verify_platform_signature` 同名对：
   - **Windows**（`:41-82`）：只认 `.exe`／`.msi`；`WinVerifyTrust` 泛化动作，`WTD_UI_NONE` ＋ `WTD_REVOKE_NONE`（离线优先：吊销查询会把更新检查绑死到 CA）＋ `WTD_SAFER_FLAG`（不采纳机器／用户级信任策略例外，只认 Authenticode 本身）。错误码映射：成功→`Trusted`、`TRUST_E_NOSIGNATURE`→`Unsigned`、`TRUST_E_SUBJECT_FORM_UNKNOWN`／`TRUST_E_PROVIDER_UNKNOWN`→`Unsupported`、其余→`Untrusted`。
   - **macOS**（`:83-146`）：只认 `.app`（`.dmg`／`.pkg` 需挂载，首轮如实记不支持）。`SecStaticCodeCreateWithPath` 失败→`Untrusted`；`SecCodeCopySigningInformation` **取不到 `flags` 键→`Unsigned`**；`flags & CS_ADHOC(0x2)`→`AdHoc`；否则由 `SecStaticCodeCheckValidityWithErrors` 定 `Trusted`／`Untrusted`。**「带签名但核不了」落 `Untrusted` 而非 `Unsigned`**，与本机探针实况一致（详见重建方案 §20）。
   - **Linux**（`:147-159`）：无通用包体签名约定，恒 `Unsupported`。
   非代码对象由 `code_bearing` 直接短路成 `Unsupported`（`.zip`／`.tar.gz`／`.AppImage` 等），否则自家常见归档包会被误拒。
4. **Simple 档三条已知边界（写文档必带，不得省略）**：HTTPS 判定按**请求地址**——kernel `HttpResponse` 不带最终生效 URL，`https → http` 降级跳转不复判；`ImmediateOnQuit`／`RelaunchNow` 经待装标记路径，只复算摘要、不经下载层，故不吃包体签名证据；Linux 与 macOS 的 `.zip` 包实际水位＝TLS＋摘要。对应文案见 `docs/api.md` §11「Simple 档的证据与已知边界」与 README 双档表。
5. **私有源两条缝**：`UpdaterOptions::headers`／`auth`（`config.h:66`／`:68`）经 `compose_request_headers`（`http.h:50`）合成——静态头先写、`AuthChallenge`（`http.h:41`）追加或改写同名，回调返 `false`＝`AuthFailed` 且请求不发；**无同名去重**（同名键按写入顺序共存，空名条目会被剔除）。
6. **`update-cancelled`**：kind 在 `events.h:30`，与 `error` 互斥、**不计连续失败数**（`events.h:60-61` 的注释即规则真源）；三个发射点集中在 `emit_cancelled`（`service.cpp:88`）——tick 取消（`:179`）、`quit_and_install`（`:258`，带 `info` 与成品 `package`）、启动补装被 `pre_apply` 否决（`:298`，`info` 空、`package` 从保留的待装标记里读回，标记本身不动）。
7. **别名面**＝`electron_compat.h`（59 行，纯别名、无第二条实现路）：`electron::kOnNextLaunch`（:36）／`installPendingUpdateIfAvailable()`／`quitAndInstall()`，文件头带 electron API ↔ fns API 对照表；改名或删别名会同时打断 `service_test.cpp` 的别名断言与 `cancel_event_test.cpp` 的 parity 用例。
8. **构建与门禁面**：`pkg_sign.cpp` 在 v2 源列表（`CMakeLists.txt:401`）；Windows 链 `version wintrust`（`:411`）、macOS 另链 `Security`／`CoreFoundation`（`:412-414`）。v2 用例共 **22 项**（`add_test` 范围 :424-561，本轮新增 `security_level` :549／`pkg_sign` :555／`cancel_event` :561）。macOS 分支在 mac 本机才真跑，Windows 分支不在本机编译——测设与六把变异锚台账见 `docs/updater-v2-rebuild-plan.md` §20。
   - dated 复核（同日 WP-10 后）：该行数字与行号已被 §10.6 覆写为 **24 项／:426-576**，保留原文是为了留下「WP-9 当时只有 22 项」的账。

## 10. 吃 electron 的 `latest.yml`（WP-10，2026-12-07）

1. **形态裁决＝适配层，不是第二条编排路**：`make_electron_feed_source()` 接在既有的 `FeedSource` 缝上（`feed.h` 只有 `fetch()`／两个工厂），把 YAML 翻成 v2 payload 后交给同一条信任序。真凭据＝这笔改动的 `git diff --name-only` 里**没有** `updater.cpp`／`manifest.cpp`／`download.cpp`（0 行改动），判定顺序因此不可能漂移。
2. **读取面真源 `electron_feed.cpp`**：`electron_yml_to_v2_payload()` :120（YAML→payload 的唯一转换点）、`resolve_url()` :60-90（scheme 直传 :69-71／站点根 :81／目录基 :83-89）、`electron_seq()` :95-106、`opens_block()` :114、`ElectronFeedSource` :312、`make_electron_feed_source()` :346。支持两种形态：现代 `files[]`（:165-169 进出块）与 electron-builder ≤26 的 legacy 顶层 `path`+`sha512`（兜底 :228-234）。
3. **刻意不支持＝报错而不是猜**（fail-closed，共 19 例，`electron_feed_test.cpp:93-151`）：`files` 之外的缩进块（顶层键是块 :171／值不在 `files` 之下 :189）、块标量 `|` 与 `>`、非三段或带预发布后缀的版本（真源 `version.h`，与 `parse_version` 同源）、摘要解不出 64 字节（:276）、`size` 溢出（`parse_uint` :40）。与发布侧 `read_latest_yml()`（`gen_release_manifest.py:133-179`）有**两处有意分叉**：客户端额外接受 legacy 单产物形态；客户端对未知顶层键只在「它是块」时拒（标量键忽略），脚本则一律拒——前者面向任意第三方 feed，后者面向自家产物。
4. **序号派生的代价要写明**：`release_seq = (major<<32)|(minor<<16)|patch`（:95-106，minor/patch >0xFFFF 或结果为 0 均拒）。这意味着**同一版本号重新发布无法表达**——electron 自己的 `latest.yml` 也没有序号概念，故这是通道固有边界而非实现缺陷；需要「同号重发」就走自家 v2 清单＋`--release-seq`。
5. **安全水位不变**：`ElectronFeedSource` **无条件要求 HTTPS**（:320-321，不看 `SecurityLevel`，与 §9.2 里「清单 TLS 门只在 Simple 生效」是两条不同的门）；产物仍走 Simple 的三条证据；`platform` 由调用方参数盖章（:296-302）而非从 YAML 猜；`ElectronFeedOptions::product` 必须与 `UpdaterOptions::product` **同值**，不一致＝`UnsupportedSchema`（用例 `electron_chain_test.cpp` 的 product 格与 `electron_feed_test.cpp:175` 各证一半）。
6. **构建与门禁面**（dated 顶面复算 2026-12-07 · 主线，以下值现测于 `5de7b1b` 树）：源列表在 `CMakeLists.txt:382-411`（末条 `async.cpp` ＝ `:410`）；v2 单测 **25 项**（`add_test` :430-587，其中 `electron_feed` :574／`electron_chain` :580／WP-12 的 `async_download` :587）＋契约 `release_chain_v2` :621（python3 缺失的显式警告在 :611-615，`fns-sign` 与 python3 同门才注册 :616）；发布链用例块与 §6 旧行号（:563/:565-578）已随本笔前移，以本节为准。五态势 `ctest -N` **88／113／115／99／126**（off／v2／v2＋SIGN／仅 BACK／全开；旧档 88／112／114／99／125 属 `5f2a3e2` 基线，见 `code-wiki/11-testing-quality.md` 顶面轮 dated 校正），ASan 子集 24/24 ＝WP-10 时代的运行账（WP-12 后未重跑，勿当现值），七把变异锚与四条如实语义差（stagingPercentage 忽略、单行 releaseNotes、预发布拒读、blockmap 不读）见 `docs/updater-v2-rebuild-plan.md` §21。
   - dated 复核（2026-12-07 · WP-11 后）：本行的**数字与用例数仍成立，行号整体 +2**（WP-11 只往 `fns_cli` 源列表 `:100-101` 插一行 `tools/cli/src/release_trust.cpp`，`CMakeLists.txt` 里 v2 侧无新增/删除用例）。现测＝源 `electron_feed.cpp@84ff572`:406→**:408**；`add_test` :426-576→**:428-578**（块内 `add_test(NAME` 计数仍 **24**）；`electron_feed` :570→**:572**／`electron_chain` :576→**:578**；契约 `release_chain_v2` :610→**:612**（块 :599-618→**:601-620**、缺 python3 警告 :600-604→**:602-606**、注册门 :605→**:607**）。逐条见 §11。

## 11. 第三阶预留位与锚点复核（2026-12-07 · WP-11 后）

> 本节＝§20 裁决的落文半边：**只写口径，不落抽象**。第三阶（字节差量／blockmap／多源下载策略）本轮**没有任何代码落地**，下列每一条都区分「已实装的锚」与「仅文档预留的位」。下游盘点为只读，见 `docs/evidence/updater-downstream-20261207/inventory.md`。

1. **`files[]` 保留数组，不扁平**：产物格＝`Artifact{url, sha512_b64, size, platform, arch}`（`updater/include/fns/updater/manifest.h:58-66`，摘要字段 :62、体积 :63）。字节差量（bsdiff／bspatch）与 blockmap 将来**就挂在这一格的 per-entry 字段上**，数组形态与 `select_artifact` 的「取第一个命中」顺序契约（`manifest.cpp:213-232`）都不动——动数组＝动契约，动一格字段＝加可选项。同一口径在 `README.zh-cn.md:648` 早有表述（「`files[]` 保持数组（不扁平成单产物），为归档内多件与未来增量分发留位」），本节把它钉到代码锚上。现状如实记：二者一律不读；electron 侧同形字段在 fns 是**忽略项**而非拒绝项（`updater/src/electron_feed.cpp:225` 把条目内未知标量直接跳过），故 `blockMapSize` 既不生效也不报错。
2. **下载策略槽＝文档级预留位，口径名 `DownloadStrategy`**：现测 `updater/`（含 `include/`、`src/`、`tests/`）**0 命中**该符号，`tools/` 与 `include/` 亦 0 命中，故**不得**在任何文档里把它写成已实装。今天承载取包语义的是 `DownloadPolicy{headers, auth, require_https, trust}`（`download.h:32-37`）——四项都回答「取哪一格、怎么取」，没有「包怎么拼」这一格；预留位的含义是把将来那一格放进**同一个策略对象**而不是新开编排分支（§10.1 同一条取舍）。
3. **私有分发缝＝`AuthChallenge`（注入源半边已补齐，dated 2026-12-07 · 线 A）**：类型 `updater/include/fns/updater/http.h:41`（回调否决＝`AuthFailed` 且请求不发），组装入口 `compose_request_headers`（`http.h:50-51`，实现 `updater/src/http.cpp:25`）。**清单 GET 与产物下载／续传走同一套组装**，四个调用点为证＝`updater/src/updater.cpp:64`（自建清单）、`updater/src/feed.cpp:41`（公开的 `make_http_feed_source`）、`updater/src/electron_feed.cpp:324`（electron feed）、`updater/src/download.cpp:217`（下载与 Range 续传，Range 一类条件头同样经 `StreamRequest.headers`，`http.h:26-30`）。静态头入口 `config.h:66`／回调入口 `config.h:68`。**注入源的凭据入口现测＝`feed.h:28-31` 的两参数（静态头＋回调，默认空）**：给了便在源内组装并走带头重载（`feed.cpp:44`／`http.h:62`），否决在源内即报 `AuthFailed`（`feed.cpp:42`）；不给＝逐字旧行为（无头 `get(url)`，`feed.cpp:38`）。**档位语义不在源里**（按裁定不搬）：Simple 的清单 HTTPS 前缀门只在内置路径判（`updater.cpp:60`），注入任何 `FeedSource` 都从 `feed_->fetch()`（`updater.cpp:53-59`）分岔而不经那道门。回归账＝`feed_test.cpp` 的 ⑨⑩⑪⑫ 四块（正向头组装／静态或回调单边／默认参数逐字旧行为／否决零请求）＋一把削 compose 的变异锚。**接入写法已落 `README.zh-cn.md` 的「私有源：请求头与鉴权回调」段**（注入源的凭据两参＋档位门不随凭据来＋自写源仍先验签），本页只钉锚。
4. **水位口径照抄真源，不升级措辞**：`Simple`＝与 electron-updater **持平**、`High`＝多给 electron 没有的**清单防篡改／防重放**——这两行的原文就是别名表 `electron_compat.h:20-21`，引用时按该表字面写，不得改写成「更严／领先」。默认值：`config.h:41` 定义 `SecurityLevel`、`config.h:64` 默认 `Simple`、`config.h:57` 默认 `InstallPolicy::DeferredAtStartup`（别名 `electron_compat.h:36` 的 `electron::kOnNextLaunch`）。三处已知收窄仍按 `docs/api.md` §11「Simple 档的证据与已知边界」与 `README.zh-cn.md:552-556` 的原文读，本页不另立一套表述；`error.h:120-122` 的 `InsecureTransport` 行动提示即「改用 https 或切 `SecurityLevel::High`」。
5. **锚点 +2 漂移（WP-11 唯一影响面）**：WP-11 只往 `fns_cli` 源列表 `CMakeLists.txt:100-101` 插了一行 `tools/cli/src/release_trust.cpp`（含注释），**其后行号整体后移，用例数与五态势不变**（块内 `add_test(NAME` 现测仍 24）。已按此覆写的格子＝本页 §5／§10.6、`docs/api.md` §11 与其段末 dated 块、`docs/en/api.md` 同段、`docs/capability-matrix.md` 补记 ①／①′ 段后新增块、`docs/en/capability-matrix.md` 同位。换算表：

   | 锚 | WP-10 记录 | WP-11 现测 |
   | --- | --- | --- |
   | `option(FENESTRA_ENABLE_UPDATER)` | :378 | **:380** |
   | v2 模块块 | :379-580 | **:381-581** |
   | v2 源列表尾（`electron_feed.cpp`） | :406 | **:408** |
   | `target_link_libraries(fns_updater PUBLIC fns_crypto fns_http)` | :404 | **:411** |
   | Windows `version wintrust`／macOS frameworks | :410-414 | **:415**／**:418** |
   | 24 项单测 `add_test` 区间 | :426-576 | **:428-578** |
   | `electron_feed`／`electron_chain` 注册 | :570／:576 | **:572**／**:578** |
   | `fns-sign` 独立门（option／if／add_executable／endif） | :544（WP-9 记） | **:586／:587／:593／:597** |
   | 契约 `add_test(NAME release_chain_v2)` | :610 | **:612** |
   | 契约块／缺 python3 警告／注册门 | :599-618／:600-604／:605 | **:601-620**／**:602-606**／**:607** |
   | 归档 `*_back` 块（option／if／endif） | :252／:253／:372 | **:252／:253／:374** |
6. **追记：本轮顺手发现的既有漂移（非 WP-11 造成）**，引用前先按现测读：
   - `examples/update_smoke` 三格＝门 `CMakeLists.txt:1638`／注册 `:1639-1640`／e2e `fns_add_e2e_test(update_back update_smoke)` `:1732`。`docs/capability-matrix.md` 补记 ④ 原文写的 `:1597-1598` 属更旧的树（`:1597` 现＝`asset_smoke`），本轮只在两档能力矩阵的 dated 块里覆写，未改写 ④ 原文。
   - 本页 §7 里「`e2e_update_back`（`CMakeLists.txt:1689-1691`）」指向的是 `fns_add_e2e_test` 宏体（现测 `add_test(NAME e2e_${name} …)` 在 **:1690**），真正的 BACK 门内注册在 **:1732**；两处不同物，引用时按需要写后者。
   - 本页 §7 的 `relaunch_win_back`（原记 `:314-318`）现测＝块 `:317-320`（`add_test` 在 :320）。
   - **判据沿用本仓纪律**：结论级行号必须按现测树 `grep -n` 字面串命中后才落笔，祖先树的数不覆写历史档，只加 dated 行。
7. **顶面复算（dated 2026-12-07 · 主线，WP-12 之后；现测树＝`5de7b1b`，五棵全新 configure）**：本项覆写第 5 项里「**用例数与五态势不变**／块内 `add_test(NAME` 现测仍 24」＝那两句自此是 WP-11 存档值。WP-12 在 v2 源列表与测试块各插了行（换算真源＝`docs/updater-v2-rebuild-plan.md` §27 四张面），逐格现测如下。

   | 锚 | WP-11 记录 | 顶面现测 |
   | --- | --- | --- |
   | `option(FENESTRA_ENABLE_UPDATER)` | :380 | **:380**（未位移） |
   | v2 源列表尾 | :408（`electron_feed.cpp`） | **:410（`async.cpp`）**；`add_library(fns_updater STATIC` :382、列表闭 `)` :411、`target_include_directories(fns_updater …)` **:412**、`target_link_libraries(fns_updater …)` **:413** |
   | 单测 `add_test` 区间 | :428-578（24 项） | **:430-587（25 项）**，首条 `error` :430、尾条 WP-12 的 `async_download` :587 |
   | `electron_feed`／`electron_chain` 注册 | :572／:578 | **:574／:580** |
   | `fns-sign` 独立门（option／if／add_executable／endif） | :586／:587／:593／:597 | **:595／:596／:602／:606** |
   | 契约 `add_test(NAME release_chain_v2)` | :612 | **:621** |
   | 契约块／缺 python3 警告／注册门 | :601-620／:602-606／:607 | **:608-629／:611-615／:616** |
   | 五态势 `ctest -N`（off／v2／v2＋SIGN／仅 BACK／全开） | 88／112／114／99／125 | **88／113／115／99／126** |

   用例名与旧树 `build-cnt10-*` 逐字比对＝差集只有 `async_download` 一条，故增量只落在含 `FENESTRA_ENABLE_UPDATER=ON` 的三档（off／仅 BACK 两档仍 88／99）。**反向锚**＝本项不覆写第 5 项那张 WP-11 表（它是那一轮的账），且今后任何 `add_test` 或源列表插入都会同时改掉上面两类数字，引用前重跑 `ctest -N` 与 `grep -n`。

   **本表可一条命令现读重算**＝`python3 scripts/fns_cmake_anchor_cells.py`（`--ref <sha>` 读那棵树的 `CMakeLists.txt`，`--file` 读副本供变异自证；每格按字面定位串取行号，任一格 0 命中即 rc=1＝它同时是漂移门）。取串有两个已踩的坑，脚本里已带注释钉住：`target_link_libraries(fns_updater` 会撞归档目标 `fns_updater_back`（排除位）；`add_test(NAME channel` 会撞 `channel_back`（改用 ` NAME … COMMAND ` 精确形，而契约 `release_chain_v2` 是折行注册，只能退回前缀形）。
