# 下游 updater 盘点（只读，2026-12-07）

> 本文件是 `docs/updater-v2-rebuild-plan.md` §19「下游迁移」的**动手半边**盘点件：只看、只记，
> **不改任何下游仓、不提 issue、不推分支**。每个格子都是本轮现测（`git rev-parse --short HEAD`
> ＋ `grep -n` 字面串），带仓内 sha；凡没实测到的都写进 §9「未测／待裁」，不写成断言。

## 0. 基线与方法

| 项 | 现测值 |
| --- | --- |
| fenestra 提交基线 | 本轮开工 HEAD `d03e1fb`；**收笔时 HEAD `24c1990`**（线 A 在此期间把 WP-11 落库＝码 `3fd4b73` ＋ docs `24c1990`，两笔均不含本清单的任何可写文件） |
| fenestra 工作树 | 开工时含 WP-11 未提交件（`CMakeLists.txt`、`scripts/test_cli_release*.cmake`、`tools/cli/src/release*.{cpp,h}` ＋ 未跟踪 `release_trust.cpp`）；本轮对其**只读**，落库后本清单所有 fenestra 锚对该 HEAD 重测过，值不变 |
| 本清单的 fenestra 锚 | `updater/` 头文件与 HEAD 逐字一致（WP-11 只动 `tools/cli/` 与 `CMakeLists.txt`），`CMakeLists.txt` 锚＝WP-11 后的 **+2 漂移**值 |
| 下游 sha 取法 | 各仓 `git rev-parse --short HEAD` ＋ `git status --porcelain` 行数记脏度 |
| v1 归档真源 | `updater-back/include/fns/updater_back/`（namespace `fns::updater_back`）——用于把「下游写的是 v1 还是 v2」逐符号对齐 |

## 1. fenestra v2 现测公开面锚（比对基准）

| v2 符号 | 锚 | 备注 |
| --- | --- | --- |
| `AutoUpdater` | `updater/include/fns/updater/updater.h:22` | 只管信任根；构造注入 client／store／profile／feed＝`:27-30` |
| `check_for_updates` | `updater.h:36` | 返回 `expected<optional<UpdateInfo>, UpdateError>` |
| `download_update` | `updater.h:40` | 便捷面，等价于用同一 client 造 `UpdateDownloader` |
| `UpdaterOptions` | `config.h:47` | `feed_url:48`／`product:49`／`channel:50`／`current_version:51`（`optional<Version>`）／`download_dir:52`／`state_path:53`／`keyring:56`／`install_policy:57`／`auto_download:58`／`poll_interval:59`／`security_level:62`／`headers:64`／`auth:66` |
| `SecurityLevel{Simple,High}` | `config.h:41-44`，默认 `Simple`＝`:62` | 水位口径见 `electron_compat.h:20-21` |
| `UpdateInfo` | `manifest.h:69-75` | `version`／`release_seq`／`channel`／`notes`／`artifacts[]` |
| `UpdateDownloader` / `DownloadPolicy` / `DownloadResult` | `download.h:47` / `:32-37` / `:39-43` | 下载目录在构造期定（`:49`），`platform`／`arch` 由调用方显式给（`:57-61`），取消＝`std::stop_token` |
| `HttpClient` | `http.h:54` | **唯一纯虚＝`get(url)`（`:58`）**；带headers 版 `:62` 与 `get_stream` `:76` 都有默认退回 ⇒ 老 Fake/自定义实现仍可编 |
| `AuthChallenge` | `http.h:41-42`；组装入口 `compose_request_headers` `:50-51` | 私有分发缝（本轮只在文档面钉锚） |
| `make_system_http_client` | `http.h:109` | 系统实现工厂，v1/v2 同名同形 |
| `ApplyStrategy` / `apply_update` / `relaunch` | `apply.h:21`（`pre_apply:26` 非纯、`apply:32` 纯）/ `:74` / `:81` | 与 v1 `apply.h:17/72/87` **同形** |
| 策略工厂 | `make_green_tree_strategy:39`／`make_nsis_strategy:64`／`make_app_bundle_strategy:68`／`make_appimage_strategy:71` | 与 v1 `apply.h:33/61/65/69` 同签名 |
| `Keyring` | `keyring.h:34`，`add:37`／`select:44`／`verify:48`／`verify_envelope:57` | v2 `add` 返回 `expected<void,…>`（v1 `updater-back/…/keyring.h:33` 是 `void`）；`SigningKey{key_id,purpose,public_key_hex}`＝`:26-30` 与 v1 同序同数 |
| `format_version` | `version.h:35` | v1 同名函数是 `format()`（`updater-back/…/version.h:25`） |
| `verify_package_digest` / `verify_package_signature` | `install.h:40` / `pkg_sign.h:59` | 包体证据两档 |

**v2 里不存在的 v1 符号**（逐条 `grep -rn` 于 `updater/include/fns/updater/`，命中数＝0）：`class Updater`
（按 `class Updater([^A-Za-z]|$)` 精确匹配＝0；v2 有的是 `AutoUpdater` `updater.h:22` 与 `UpdaterService`
`service.h:52`）、`struct UpdateConfig`、`check_now`、`download_now`、`download_async`、`AsyncDownload`、
`DownloadOptions`、`format`（`std::string format(` ＝0）、`manifest_url`、`state_file`、
`sign_ed25519`（只在 `updater/tests/` 与 `tools/sign/src/main.cpp`，非公开头）。
另有一处**名字还在但语义搬家**：`public_key_hex` 在 v2 只属于 `SigningKey`（`keyring.h:29`），
不再是配置字段——`UpdaterOptions` 里没有它（见 §7-B 第 2 行）。

## 2. mdpad（`/Users/lin/Projects/mdpad`，HEAD `b241744`，工作树干净）

接线机制＝**活树 `add_subdirectory`，无 pin**：

| 格 | 锚 | 分类 |
| --- | --- | --- |
| 打开开关 | `CMakeLists.txt:20 set(FENESTRA_ENABLE_UPDATER ON)`（无条件） | B（版本敏感） |
| 引入 | `CMakeLists.txt:21 add_subdirectory(${FENESTRA_ROOT} fenestra)` | B |
| 链接 | `CMakeLists.txt:31`、`:91`（`fns_updater`） | A（目标名 v2 未变） |
| 头 | `src/commands.cpp:20-22`（`apply.h`／`updater.h`／`version.h`） | A |
| 持有对象 | `src/commands.cpp:37 unique_ptr<fns::updater::Updater>`、`:144 make_unique<Updater>` | **B**（v2 类名 `AutoUpdater`） |
| 配置 | `src/commands.cpp:137 fns::updater::UpdateConfig cfg` | **B**（v2 `UpdaterOptions`；`manifest_url`→`feed_url`） |
| 检查 | `src/commands.cpp:195`、`:373 g_updater->check_now()` | **B**（v2 `check_for_updates`，且返回多一层 `optional`） |
| 版本串 | `src/commands.cpp:202`、`:338 fns::updater::format(...)` | **B**（v2 `format_version`，`version.h:35`） |
| 下载 | `src/commands.cpp:381`、`:383 g_updater->download_now(*info, dest)` | **B**（v2 `download_update(info, platform, arch, …)`：目标目录改由 `options.download_dir` 定，文件名不再由调用方给） |
| 应用 | `src/commands.cpp:391 fns::updater::apply_update(*package, flush)` | A |
| 重启 | `src/commands.cpp:403 fns::updater::relaunch(exe, argv)` | A |
| 版本解析 | `src/commands.cpp:130 parse_version`、`:197 to_string(info.error())`、`:128` 附近 `UpdateError` | A |
| 策略实现 | `src/commands.cpp:300-322 class SaveFlushStrategy final : ApplyStrategy`（`pre_apply:310`／`apply:315`） | A（与 v2 `apply.h:26/32` 逐字同形） |
| NSIS 选项 | `src/commands.cpp:327-339 NsisOptions`＋`make_nsis_strategy`（字段 `installed_path`/`installed_exe`/`expected_version`） | A（v2 `apply.h:46/48/50/64`） |
| 其余策略 | `src/commands.cpp:342 make_app_bundle_strategy()`、`:345 make_appimage_strategy()` | A（v2 `apply.h:68/71`，无参） |
| 单测 | `tests/updater_verify_test.cpp:20-22`（头）、`:28/:69-71 UpdateConfig`、`:104/:120 check_now` | **B**（同 §2 的动词面） |
| JS 客户端 | `frontend/package.json:16` ＋ `frontend/package-lock.json:11` 以 `file:../../fenestra/packages/fenestra-client` 引；`frontend/src/main.ts:3/:547`、`frontend/src/bindings.gen.ts:3` | A（v2 未动 `invoke/onEvent/confirm` 语义；本轮未跑 JS 侧实测） |
| 文档引用 | `docs/release-signing.md:17` 写「与 Fenestra `fns-sign` / `fns::updater::sign_ed25519` 约定一致」 | B（**文档级**：`sign_ed25519` 不在 v2 公开头，见 §1 末段） |

同名不同物提醒：`src/commands.cpp:190 struct UpdateInfo`（mdpad 自己的 IPC DTO，`:192/:199/:209` 构造它）与
`fns::updater::UpdateInfo`（`manifest.h:69`）不是一个类型；`make_platform_strategy`（`:327`）＝ mdpad 自己的函数名。

## 3. mote（`/Users/lin/Projects/mote`，HEAD `a787bd3`，5 个脏件均在 `tools/release/*`）

接线机制＝**开关 + pin**（比 mdpad 温和）：

| 格 | 锚 | 分类 |
| --- | --- | --- |
| 总开关（默认 OFF） | `native/CMakeLists.txt:20 option(MOTE_FENESTRA_SHELL … OFF)` | — |
| 开关联动 | `native/CMakeLists.txt:23-25 set(FENESTRA_ENABLE_UPDATER ON … FORCE)` | A（v2 option 名未变） |
| 取根目录 | `native/CMakeLists.txt:26-32 MOTE_FENESTRA_ROOT`／环境变量 `FENESTRA_ROOT` | A |
| 链接 | `modules/update/CMakeLists.txt:34-39 add_library(mote_update_fenestra …)` ＋ `target_link_libraries(… fns_updater)` | A |
| **pin** | `tools/release/FENESTRA_REF.txt:5 = a2aec74f8357677b6a78bb508d7b59cb20440d70`（2026-12-04） | 见下「pin 实况」 |
| CI 真编面 | `.github/workflows/ci.yml:143`（读 pin）＋`:175-190`（`-DMOTE_FENESTRA_SHELL=ON` 配置并构建 `update_fenestra_tests`） | — |
| 发布同样开 | `.github/workflows/release-windows.yml:70`、`:158` | — |

**pin 实况（现测）**：`git merge-base --is-ancestor 4809c8e a2aec74` ⇒ **pin 早于 WP-0**，即 mote 现在编的是
**v1 树**；v1 `keyring.h:31-47` 的 `SigningKey{key_id,purpose,public_key_hex}`／`void add()`／成员
`verify(KeyPurpose, string_view, span<const std::byte>, span<const std::byte>)` 与 mote 的写法逐字对得上
（`modules/update-fenestra/src/update_fenestra.cpp:52-58 makeUpdateKeyring`、`:79-80 keyring.verify(...)`）。
v2 侧这三处形状未变（`keyring.h:26-30/37/48-50`），差别只有 `add` 返回 `expected<void,…>`（mote 未接返回值，兼容）。

| mote 调用点 | 锚 | 分类 |
| --- | --- | --- |
| `Keyring`／`KeyPurpose::Manifest`／`verify` 成员／`UpdateError` | `modules/update-fenestra/src/update_fenestra.cpp:35-48`（`KeyErrorText`）、`:52-58`、`:79-88`；`include/mote/update_fenestra.h:21/28/33`；`native/tests/update_fenestra_tests.cpp:112-235` | A（v2 同形；错误码 `KeyNotFound`/`KeyAmbiguous`/`InvalidKey` 均在 v2 `error.h` 枚举里） |
| 注入 `HttpClient`（mac 自定义实现） | `shell/mac/updater_adapters.inc:8-11`（`MacHttpClient`） | A（v2 `http.h:54` 唯一纯虚是 `get(url)`；带 headers／stream 均有默认退回） |
| 系统 client（win） | `shell/win/updater_win_fenestra_net.inc:21 make_system_http_client()`；`:4-6` 的 `UpdateError` 文案表 | A（`http.h:109`） |
| `AsyncDownload *` 句柄 | `shell/mac/updater_fenestra_install.inc:63`、`:128-129`；`shell/win/updater_win_fenestra_flow.inc:41` | **B**（v2 无 `AsyncDownload`；取消＝`std::stop_token`＋`DownloadProgress`，`download.h:57-61`／`http.h:76-78`） |
| `fns::updater::Updater&`／`make_unique<Updater>` | `shell/mac/updater_fenestra_install.inc:103`、`:190`；`shell/win/updater_win_fenestra_flow.inc:174` | **B**（→ `AutoUpdater`，`updater.h:22`） |
| `DownloadOptions` | `shell/mac/updater_fenestra_install.inc:115`；`shell/win/updater_win_fenestra_download.inc:46-48` | **B**（→ `DownloadPolicy`，`download.h:32-37`） |
| `download_async(info, dest, options)` | `shell/mac/updater_fenestra_install.inc:129`；`shell/win/updater_win_fenestra_flow.inc:176` | **B**（→ `download_update`/`UpdateDownloader::download`，参数改 `(info, platform, arch, progress, stop)`） |
| `UpdateConfig` ＋ `config.manifest_url` | `shell/mac/updater_fenestra_install.inc:188-189`；`shell/win/updater_win_fenestra_flow.inc:172-173` | **B**（→ `UpdaterOptions.feed_url`，`config.h:48`） |
| `apply_update`／`make_nsis_strategy`／`make_green_tree_strategy` | `shell/mac/updater_fenestra_install.inc:145`；`shell/win/updater_win_fenestra_install.inc:18-19`、`:50-52` | A（v2 `apply.h:74/64/39`） |
| `UpdateErrorText`（下载/校验文案表） | `shell/mac/updater_fenestra_install.inc:5-28` | A′（有 `default:` ⇒ 仍可编；但「更新包 SHA256 校验失败」措辞对 v2 失实——v2 清单摘要＝SHA-512，`manifest.h:62`；新增错误码全落 `default:`） |
| mote 自己的 `manifest_url` | `modules/update/include/mote/update_engine.h:88-89`；`shell/mac/updater_controller.inc:68-70`（`mote::UpdateEngineConfig`） | 非 fenestra API（**同名不同物**，勿误迁） |

## 4. xiaotu-inventory（`/Users/lin/Projects/xiaotu-inventory`，HEAD `0d83ae4`，工作树干净）

- `grep -rn` 于 `--include='CMakeLists.txt' --include='*.cmake'`：`fns_updater`／`FENESTRA_ENABLE_UPDATER`／
  `FENESTRA_ROOT` 合计 **0 命中**；`fns::updater`／`@fenestra-js/client` 于 `*.cpp/*.h/*.mm/*.ts/*.json` **0 命中**。
  ⇒ 分类 **C：下游还没用本仓 updater**。fenestra 只出现在规划散文（`docs/重构方案-Fenestra-Vue3.md:210`、
  `docs/重构方案-文件级映射.md:192/196/213/214`、`experience/projects/fenestra/lessons.md:12/16/103`、
  `experience/INDEX.md:15/16`）。
- 同名字面串要区分：`shell/win/shell_relayup.h:18-19`／`shell/win/shell_relayup.cpp:250-253` 的
  `feed_url`／`tree_feed_url`＝xiaotu 指向 **relayup** 自有更新器的 feed，与本仓 `UpdaterOptions::feed_url`
  只是撞名；它的更新链走 relayup（见 §5）。

## 5. relayup（`/Users/lin/Projects/relayup`，HEAD `4ab2ff9`，工作树干净）

- `grep -rni` 于 `CMakeLists.txt/*.cmake/*.cpp/*.h/*.ps1/*.json`：`fenestra`／`fns_` 合计 **0 命中**。
- 自带一套独立更新链：`CMakeLists.txt:160-161 add_executable(relayup_app …)`、`:163` 注释「稳定
  bootstrapper：监督 relayup_app……自身不参与自更新」、`:334 -DUPDATER=$<TARGET_FILE:relayup_app>`。
  ⇒ 分类 **C（真空格）**：既不受 v2 影响，也不构成 v2 的验收样本。

## 6. 附：pin 型消费者（plan §19 已列，本轮补测）

| 仓 | HEAD | pin（`cmake/FenestraVersion.cmake:3-4`） | 现测判定 |
| --- | --- | --- | --- |
| dev_card_cpp | `6371e7d` | `0.2.1-beta.143+3458fef` / `3458fef1e56d…` | `merge-base --is-ancestor 4809c8e 3458fef` ⇒ 早于 WP-0＝**v1 树**；该树 `updater/include/fns/updater/updater.h` 里 `class AutoUpdater` **0 命中** |
| devcard2 | `7dc84e7` | `0.3.0+4d82027` / `4d82027ad9fb…` | 同上（v1 树，`AutoUpdater` 0 命中）；`shell/fenestra/CMakeLists.txt:6` FORCE ON、`:56` 链 `fns_updater`；`app_bootstrap.cpp:78 relaunch`、`update_apply.cpp:17/23/27/33/44/98/101/137/140/147`（`ApplyStrategy`/`NsisOptions`/`make_nsis_strategy`/`UpdateError`）＝**与 v2 同形**；`commands_update.cpp:35 UpdateService::check_now` 是 devcard 自己的方法名 |

⇒ 两仓在**抬 pin 之前不会红**；抬 pin 时才落到 §7-B 的动词表。

## 7. 三分类汇总

### A. v2 直接兼容（改仓不需要动这些格子）

1. CMake 面：option 名 `FENESTRA_ENABLE_UPDATER`、目标名 `fns_updater`（`CMakeLists.txt:380`／`:382-409`，
   WP-11 后 +2 漂移值）。
2. 应用层全套：`ApplyStrategy`（含 `pre_apply` 非纯＋`apply` 纯的契约）、`apply_update`、`relaunch`、
   `NsisOptions`＋`make_nsis_strategy`、`make_green_tree_strategy`、`make_app_bundle_strategy`、
   `make_appimage_strategy` —— v1↔v2 签名逐字同（`updater-back/apply.h:17/23/33/61/65/69/72/87` vs
   `apply.h:21/26/32/39/64/68/71/74/81`）。实测样本＝mdpad `src/commands.cpp:300-345/391/403`、
   mote `shell/*updater_*fenestra_install.inc`、devcard2 `update_apply.cpp`。
3. `Keyring`/`SigningKey`/`KeyPurpose`/成员 `verify`/`verify_envelope`（`keyring.h:26-57`）：mote
   `update_fenestra.cpp:52-88` 的写法在 v2 下仍成立（唯一差别＝`add` 多了返回值，忽略它兼容）。
4. 类型底座：`UpdateError` 枚举（v1 值在 v2 全在）、`to_string(UpdateError)`、`parse_version`、
   `ReleaseChannel`、`HttpClient`（只 `get(url)` 纯虚）、`make_system_http_client`、`HttpHeaderEntry`、
   `UpdateInfo.notes/version`（`manifest.h:70/73`）。

### B. 需迁移动词（下游要改的格子，v1 → v2 映射）

| v1 写法（下游现测锚） | v2 目标 | 迁移动作 |
| --- | --- | --- |
| `Updater`（mdpad `commands.cpp:37/144`；mote `install.inc:103/190`、`flow.inc:174`） | `AutoUpdater`（`updater.h:22`） | 改名＋构造参数顺序（options 在前，注入项 `:27-30`） |
| `UpdateConfig{manifest_url, public_key_hex, current_version, state_file, …}` | `UpdaterOptions`（`config.h:47`） | `manifest_url`→`feed_url:48`；`state_file`→`state_path:53`（`std::string`）；`public_key_hex` **无对应**——v2 取消了「空 keyring 回退裸公钥」这条旧路（`keyring.h:32-33` 注释），须改 `keyring.add()`；`current_version` 由 `Version` 变 `optional<Version>`（`:51`）；`profile`/`state_store` 移到构造函数（`updater.h:29-30`） |
| `check_now()` → `expected<UpdateInfo,…>` | `check_for_updates()` → `expected<optional<UpdateInfo>,…>`（`updater.h:36`） | 动词改名＋**多剥一层 `optional`**（nullopt＝服务端无更新，与 error 分家） |
| `download_now(info, dest_path)` | `download_update(info, platform, arch, progress, stop)`（`updater.h:40`／`download.h:57`） | 落地目录改由 `options.download_dir:52` 决定，成品路径从 `DownloadResult.path`（`download.h:40`）读回；要显式给 `platform`/`arch` |
| `download_async(...)` ＋ `AsyncDownload` 句柄（mote `install.inc:63/128`、`flow.inc:41/176`） | `std::stop_token` ＋ `DownloadProgress`（`download.h:26/57-61`、`http.h:76-78`） | 句柄语义换成 stop_token/回调；进度终态契约见 `download.h:24-25`（只在摘要校验通过后报「完成」） |
| `DownloadOptions`（mote `download.inc:46-48`） | `DownloadPolicy{headers,auth,require_https,trust}`（`download.h:32-37`） | 字段一一对不上号，需按语义重写；私有鉴权走 `AuthChallenge`（`http.h:41`） |
| `format(version)`（mdpad `commands.cpp:202/338`） | `format_version(version)`（`version.h:35`） | 改名 |
| 清单信任语义（下游默认「拿到清单就解析」） | `SecurityLevel`（`config.h:41/62`）＋信任根顺序（`updater.h:19-21`） | 默认档＝`Simple`＝electron-updater 持平；要清单本身防篡改／防重放须显式 `High`＋登记公钥。下游若要保住 v1 的「签名清单」强度，**迁移时要显式写 `security_level = High`**，否则开箱落到 Simple |
| 文档级符号 `fns::updater::sign_ed25519`（mdpad `docs/release-signing.md:17`） | 无公开头（仅 `updater/tests/`＋`tools/sign/src/main.cpp`） | 改口径指向 `fns-sign`，不要指向库符号 |

### C. 下游还没用 updater 的空格

| 仓 | 证据 | 空格性质 |
| --- | --- | --- |
| xiaotu-inventory | §4：CMake 与代码 grep 全 0 命中 | 不链接；更新链外派给 relayup；`feed_url` 系同名不同物 |
| relayup | §5：`fenestra`／`fns_` 全 0 命中 | 完全独立更新框架，非本仓下游 |

## 8. 盘点顺手撞到的事实（只记不改）

1. **mdpad 是「即时断链」型**：`CMakeLists.txt:20-21` 无条件 ON ＋ `add_subdirectory(${FENESTRA_ROOT})`
   指向活树，没有 pin 也没有版本探针 ⇒ fenestra 主干一抬 `fns::updater::Updater`/`UpdateConfig`/
   `check_now`/`format`（§7-B 的四个名字），mdpad 的 `src/commands.cpp` 与 `tests/updater_verify_test.cpp`
   当场编不过。**本轮未做 mdpad 真编验证（未测）。**
2. **mote 的 pin 注释宣称有 configure 期守卫，实测不存在**：`tools/release/FENESTRA_REF.txt:3` 与
   `.github/workflows/ci.yml:139` 都写「native/CMakeLists.txt 的 API 符号探针在 configure 期拦截版本漂移」，
   但 `grep -rn "探针" native/`＝**0 命中**、`native/CMakeLists.txt` 内 `grep -c 探针`＝**0**，
   `native/cmake/` 只有 `macos.cmake`/`windows.cmake`。⇒ 抬 pin 时不会有 configure 期拦停，漂移直接落到编译期。
3. **mote 的 v1 动词集中在默认关闭的开关后面**：`native/CMakeLists.txt:20` 的 `OFF` ＋
   `modules/update/CMakeLists.txt:34` 的 `if(MOTE_FENESTRA_SHELL)`，但 CI 的 windows-fenestra job 显式打开
   （`ci.yml:185`），所以迁移**不能靠「本地默认构建没红」判定**。
4. **`Keyring::add` 的返回值在 v2 有意义**（登记即校验坏钥＝`InvalidKey`，`keyring.h:36-37`）：mote
   `update_fenestra.cpp:55-56` 忽略返回值＝坏钥要等到验签才炸。属可选加固，不是破坏。
5. **sha512 与文案**：v2 清单摘要字段＝`sha512_b64`（`manifest.h:59/62`）＋ `DownloadResult.digest` 为 SHA-512
   （`download.h:42`）；mote 的用户可见文案与注释仍写 SHA256——`shell/mac/updater_fenestra_install.inc:15`
   「更新包 SHA256 校验失败，已放弃安装」、`:166`「清单缺少 macOS zip 或完整 SHA256…」、
   `shell/win/updater_win_fenestra_flow.inc:68`「更新包校验失败（SHA256 不一致）…」＋同文件 `:2/:152` 注释。
   不报错但失实（错误码走 `UpdateError`，文案不参与判定）。
6. **electron 通道是新获得、下游未用的面**：`AutoUpdater` 构造第 5 参 `feed`（`updater.h:30`，接
   `make_electron_feed_source`）、`InstallPolicy::DeferredAtStartup`（`config.h:24/57`）与
   `electron_compat.h:20-21/36/43-61` 的别名层——四仓的 `*.cpp/*.h/*.hpp/*.mm/*.inc/CMakeLists.txt` 里
   `grep -rni electron` **全 0 命中**（本轮实测），即无人用这条通道。

## 9. 未测／待裁

| 项 | 状态 |
| --- | --- |
| mdpad / mote / devcard2 各仓**真编一次** v2 树（抬 pin 或换活树后的构建结果） | 未测（本轮纯只读，未在任何下游仓跑 cmake/编译） |
| mote `update_fenestra_tests`（`native/CMakeLists.txt:204-216`）在 v2 下的用例会否通过 | 未测 |
| mdpad `frontend` 侧 `@fenestra-js/client` 的 JS 运行时兼容（v2 未动 invoke 语义，但没跑过） | 未测 |
| xiaotu / relayup 是否规划接入本仓 updater | 无证据（仅在 xiaotu 的规划散文里提到 fenestra，见 §4），待裁 |
| mdpad `docs/release-signing.md:17` 的 `sign_ed25519` 提法要不要改口径 | 待裁（跨仓文案，本轮不动） |
| mote `FENESTRA_REF.txt:3`／`ci.yml:139` 宣称的符号探针是否曾存在过（历史版本） | 未测（只证 HEAD `a787bd3` 树内 0 命中） |
