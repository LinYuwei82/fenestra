# 08 自动更新器（updater-back/，v1 备用档）

> **v1 备用档（2026-12-07 · WP-1 改名笔）**：`fns_updater` 参照 electron-updater 从零重建，原名 `FENESTRA_ENABLE_UPDATER`／`fns_updater`／`fns::updater` 归新模块（`docs/updater-v2-rebuild-plan.md`）。本页所述即旧档，开关 `FENESTRA_ENABLE_UPDATER_BACK`、命名空间 `fns::updater_back`；旧档 12 项测试名统一带 `_back` 后缀。

> 可选模块：默认**不编译**，`-DFENESTRA_ENABLE_UPDATER_BACK=ON`（`CMakeLists.txt:236`）产出静态库 `fns_updater_back`（:238-261，链 `fns_crypto` + `fns_http`，Windows 加 `version` lib）。布局：`updater-back/include/fns/updater_back/*.h` + `updater-back/src/*.cpp` + `updater-back/tests/`；vendored TweetNaCl 已中立化到 `crypto/third_party/tweetnacl/`（`fns-sign` 独立门 `:364`）。设计文档：`docs/updater-win-apply.md`、`docs/catchup-release-chain.md`。

## 1. 设计不变式

1. **先验签、后解析、再校验、原子落盘**——hash/size 校验刻意不暴露为公开 API，只能作为 `check_now/download_now/download_async/apply_update` 编排的内部步骤（`updater.h` 注释 + `README.zh-cn.md`）。
2. **profile 永不见未验签字节**（`manifest.h` 硬性顺序约定）。
3. 无外部密码学/网络依赖：Ed25519 用 vendored **TweetNaCl**（公有领域，`fns_crypto` 目标，`CMakeLists.txt:59-64`）；网络走系统 API（WinHTTP / NSURLSession / libcurl，缺失降级 `UnsupportedPlatform`，见 [04 §6](04-platform-layer.md)）。
4. **手动触发**：仅 `check_now()`，无后台轮询。

## 2. 配置与主类（`include/fns/updater_back/updater.h:22-104`）

- `UpdateConfig{manifest_url, public_key_hex, current_version, state_file, channel, keyring, profile, state_store}`（后三项为聚合初始化兼容追加）。
- `Updater{check_now, download_now, download_async}`。
- `DownloadOptions{max_attempts=1, on_progress, on_complete}`；`AsyncDownload{stop_source, future}` + `cancel/valid/wait`——重试仅针对 `Network/HttpStatus`；取消返回 `Cancelled` 且不留半成品；`size=0` 跳过体积判据但 SHA-256 仍必须匹配；已知总大小时最后一次进度只出现在哈希校验与落盘成功之后（防"100% 但失败"）。

## 3. 清单与验签

### 3.1 信封与 manifest（`manifest.h:17-86`，实现 `src/manifest.cpp`）

- 外层 `SignedEnvelope{payload_b64, signature_b64, key_id?}`：先对 payload **原始字节** Ed25519 验签再解析，防篡改字段生效（`parse_envelope` :55）。
- payload v1 字段：`schema(=1) / version / release_seq / url / sha256 / size(可缺省=0) / notes / channel(stable|beta)`；`UpdateInfo{version, release_seq, url, sha256_hex, size, notes, channel}`。
- `ManifestProfile{supports(schema,product), parse(payload_json)}`：注入 v2 profile 仍复用同一套 Keyring 验签；未注入用内置 `make_schema_v1_profile`（`SchemaV1Profile`，`manifest.cpp:205`）；profile 不认领→回退内置 v1→仍不认领→`UnsupportedSchema`。

### 3.2 Keyring 多密钥（`keyring.h:17-55` + `src/keyring.cpp`）

`KeyPurpose{Manifest, Appcast}`、`SigningKey{key_id, purpose, public_key_hex}`、`Keyring::add/empty/size/select/verify`（多命中→`KeyAmbiguous`，未命中→`KeyNotFound`）；`cfg.keyring` 非空优先于 `public_key_hex`；自由函数 `verify_envelope(ring, purpose, envelope)` 支持 appcast 独立验签。

### 3.3 渠道 / 防降级 / 防重放

- `channel.h:9-28`：`ReleaseChannel{Stable=0,Beta=1}` + `channel_accepts`——订阅 stable 拒 beta（`ChannelNotAllowed`）；订阅 beta 同时收两种（灰度回退友好）。
- `state.h:17-61` + `src/state.cpp`：`ReleaseState{last_seq,last_version}`、`ReleaseCursor{seq,version}`、`ReleaseStateStore{last_seen_seq,commit_seq}`（可注入自定义 store 隔离多产品/多渠道）、`make_file_release_state_store`（默认单记录文件格式，`FileReleaseStateStore` :135）、`write_file_atomic`。
- 判重语义留在 `Updater`：`release_seq` 回退→`ReplayDetected`；同序号不同版本→拒绝（同 seq 无版本证据→`CursorVersionMissing`）；清单版本低于当前→`DowngradeRejected`；**仅当 seq 前进才 commit**（`src/updater.cpp:213-323` check_now 六步流：取信封→parse→解码→验签→identity/profile→channel→回放/降级/cursor→commit）。
- `error.h:9-106`：24 值 `UpdateError` 枚举 + `to_string` + `error_detail`。

## 4. 下载（`src/updater.cpp`）

同步 `download_and_write`（:47-85：size 判据 + sha256 比对 + 原子写）；异步 `stream_download_to_file`（:90+：`.tmp` + `Sha256Stream` 流式哈希，进度延迟到校验通过）；`download_now`（:325）/`download_async`（:338）。三平台下载语义一致：默认跟随重定向（≤20 跳）、连接超时 15s、整体 30s（复用 `fns_http`，`http.h:18-64` 别名到 kernel `HttpResponse/HttpChunkSink`）。

## 5. 应用与重启（`apply.h:17-91` + `src/apply*.cpp`）

- `ApplyStrategy{pre_apply, apply}`：`pre_apply` 在交换前做可取消的确认/保存，返回 false→`Cancelled`。
- 内置策略：
  - `make_nsis_strategy(NsisOptions)`（`NsisStrategy`，`apply.cpp:264`）：静默执行 `<package> /S`；安装后校验读注册表 HKCU `InstallLocation/DisplayVersion`——**与 `packaging/fenestra.nsi` 写的键即契约**（nsi :23-24, 35-44）；`NsisOptions{silent_args, installed_path, installed_exe, expected_version, wait_timeout, runner, version_probe}`。
  - `make_green_tree_strategy(install_root)`（:252）：便携目录整树替换（`.old/.new`，`replace_tree` :126）。
  - `make_app_bundle_strategy()`（macOS .app zip，ditto 解包保留签名资源，目录交换 :178/:306）。
  - `make_appimage_strategy()`（Linux 原地替换：`APPIMAGE` 环境变量定位自身，复制为 `<name>.new` 后 rename 交换，旧文件留 `<name>.old` :85/:327；PE/AppImage 探测 `src/pe_detect.cpp`）。
  - DEB/RPM 明确走系统包管理器，框架不负责。
- `apply_update(path, strategy)`（:361）；**单参重载 `[[deprecated]]`**（:374）——生产代码一旦调用即被
  `-Wdeprecated-declarations`＋`-Werror` 挡在编译期（原 `check_deprecated_apply.py` 静态门已随 v2 重建删除，见重建方案 §11.2 A）。
- `relaunch(executable, argv)`（:406）：POSIX `execv` 替换进程 / Windows `CreateProcessW` + `ExitProcess(0)`；**成功一律不返回，返回即失败**；前置要求先 `Runtime::release_single_instance()`（:13.1 节口径，POSIX 有 FD_CLOEXEC 天然释放但统一先放）；单参重载同已废弃（:450）。

## 6. 测试

`updater-back/tests/`：主套件 `updater_test.cpp` + `updater_test_support/{codec,check,download,profile,state}.cpp`；`apply_test.cpp`、`pe_detect_test.cpp`、`nsis_verify_test.cpp`、`relaunch_win_test.cpp`；HTTP 面 `http_test.cpp`/`http_body_test.cpp`/`http_stream_test.cpp`（配 `local_http_server.{h,cpp}` 本地回环服务器）；`sign_test.cpp`、`channel_test.cpp`、`keyring_test.cpp`。注册于 `CMakeLists.txt:272-352`。端到端样例 `examples/update_smoke/`（页面触发检查→下载校验）。真机证据：`docs/evidence/updater-win-apply-20261204`、`relaunch-20261204`。
