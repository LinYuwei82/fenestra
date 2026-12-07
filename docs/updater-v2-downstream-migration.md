# Fenestra v2 更新器 · 下游迁移映射（WP-8 只读盘点＋拆单）

> 本文件＝线 C 产出：**只读盘点**，不改任何下游仓、不改本仓 `CMakeLists.txt` 与 `updater/**`。
> 与 `docs/updater-v2-rebuild-plan.md` §19 的关系：§19＝落地轮的盘点快照（含 devcard 两家），
> 本文件＝**逐格映射表＋语义差清单＋复现配方＋拆单**，并把 §19 里已过时的行数按 2026-12-07 现测覆写。
> 任何跨仓改动与跟踪 issue 创建都**等明示词**；本笔只落这份文档与 `/tmp` 正文草稿。
> 节号约定：**§0–§7＝本文件**；写作 `§19`／`§22` 之类指 `docs/updater-v2-rebuild-plan.md` 的节。

## 0. 口径与现测基线

| 仓 | 本机路径 | 现测 HEAD | 接入姿势 | 工作树 |
| --- | --- | --- | --- | --- |
| fenestra | `/Users/lin/Projects/fenestra` | `5f2a3e2` | — | 干净（本笔只写 `docs/`） |
| mdpad | `/Users/lin/Projects/mdpad` | `b241744` | `add_subdirectory` ＋ 构建期注入清单地址 | 干净 |
| mote | `/Users/lin/Projects/mote` | `a787bd3` | `add_subdirectory` ＋ pin 文件 `tools/release/FENESTRA_REF.txt:4` | `tools/release/` 三件被他轮在改，本笔未碰 |
| dev_card_cpp | `/Users/lin/Projects/dev_card_cpp` | `6371e7d` | `FetchContent` 归档（pin `3458fef`） | 未碰 |
| devcard2 | `/Users/lin/Projects/devcard2` | `7dc84e7` | `FetchContent` 归档（pin `4d82027`） | 未碰 |
| xiaotu-inventory | `/Users/lin/Projects/xiaotu-inventory` | `0d83ae4` | 不链接本仓更新器 | 未碰 |
| relayup | `/Users/lin/Projects/relayup` | `4ab2ff9` | 不链接本仓更新器 | 未碰 |

- 行号一律由 `grep -n` 对现工作树／`git grep -n <pat> HEAD` 现测；sha 一律现读，不引「main」。
  **本仓侧锚全部钉 `5f2a3e2`**（含 `CMakeLists.txt:380/:382/:410`；线 B 的在途笔已使该文件
  `:410 → :412` 位移，故按 HEAD 引，不按工作树）。
- 四条 pin 的谱系判定（都是 v1 树，故**今天全绿**＝breaking 尚未兑现）：

```
git merge-base --is-ancestor <pin> 4809c8e   # 4809c8e ＝ WP-1 改名笔（v1 → updater-back）
a2aec74f  (mdpad 同树 / mote pin) → 是祖先
3458fef1  (dev_card_cpp pin)      → 是祖先
4d82027a  (devcard2 pin)          → 是祖先
```

- **对基线清单的三处现测覆写**（引用时以本节为准）：
  1. mote 含 `fns::updater::` 的**跟踪源件＝11 个**（＋`modules/update/CMakeLists.txt` 注释＝12 件），
     不是 9 个：`git -C /Users/lin/Projects/mote grep -l "fns::updater::" HEAD -- '*.cpp' '*.h' '*.inc' '*.hpp'`
     → `shell/mac/{updater_adapters,updater_controller,updater_fenestra_install,updater_mac_http}.inc`、
     `shell/win/{updater_win_fenestra_download,updater_win_fenestra_flow,updater_win_fenestra_install,updater_win_fenestra_net}.inc`、
     `modules/update-fenestra/{include/mote/update_fenestra.h,src/update_fenestra.cpp}`、`native/tests/update_fenestra_tests.cpp`。
     （`grep -r` 会多计 `build/local-e2e/update_probe.mm`＝被 `.gitignore:8 /build/` 忽略的探针副本，非源件。）
  2. mote 的异步面比基线多一处：除 `shell/mac/updater_fenestra_install.inc` 与 `shell/win/updater_win_fenestra_flow.inc`，
     还有 **`shell/win/updater_win_fenestra_download.inc:46/:48`**（`fenestra_download_options` 造 `DownloadOptions`）。
  3. **本地另有两家 v1 消费方未列入「只有两家」口径**：`dev_card_cpp`（2 个源件）与 `devcard2`（10 个源件，
     `shell/fenestra/{app_bootstrap,update_apply,update_helper,update_service}.cpp`＋`tests/update_*`）。
     两家 pin 均在 `4809c8e` 之前⇒breaking 只在抬 pin 时兑现。本文件的逐格表**只做 mdpad／mote**
     （＝直接吃工作树的样本），devcard 两家按 §19 结论另笔跟。
- `xiaotu-inventory`／`relayup` 对本仓更新器**零引用**（否定结论，附命令与输出）：

```
$ grep -rl "fns/updater\|fns::updater\|fns_updater" /Users/lin/Projects/xiaotu-inventory \
      --include='*.cpp' --include='*.h' --include='*.inc' --include='CMakeLists.txt' | wc -l
0
$ grep -rn "fns_updater" /Users/lin/Projects/relayup --include='*.txt' --include='*.cmake' | wc -l
0
（relayup 同形两条命令皆 0 命中；xiaotu-inventory 的 cmake 目标面亦 0）
```

- v2 树（按已入库的 `5f2a3e2` 取证）里 v1 符号**全 0 命中**＝即时断链型的硬证，非静默错。
  右列是同一命令换路径的正向对照（证「取值通道非空」，非永绿判式）：

```
$ cd /Users/lin/Projects/fenestra
$ for p in "class Updater " "struct UpdateConfig" check_now download_now download_async AsyncDownload;
    do printf "%-20s updater=%s updater-back=%s\n" "$p" \
        "$(git grep -l -- "$p" 5f2a3e2 -- updater 2>/dev/null | wc -l | tr -d ' ')" \
        "$(git grep -l -- "$p" 5f2a3e2 -- updater-back 2>/dev/null | wc -l | tr -d ' ')"; done
class Updater        updater=0 updater-back=1
struct UpdateConfig  updater=0 updater-back=1
check_now            updater=0 updater-back=6
download_now         updater=0 updater-back=3
download_async       updater=0 updater-back=2
AsyncDownload        updater=0 updater-back=2
```

  v1 原件在 `updater-back/include/fns/updater_back/`（9 个头，`ls` 现测），命名空间 `fns::updater_back`
  （`updater-back/include/fns/updater_back/updater.h:20`）。

- **异步面（线 B）现况**：已入库的 `5f2a3e2` 里 v2 **无任何异步符号**（否定结论按 HEAD 取证）：

```
$ git grep -l "download_async\|AsyncDownload" 5f2a3e2 -- updater | wc -l
0
# 正向对照（证明取值通道非空，同一命令换路径即命中）：
$ git grep -l "download_async\|AsyncDownload" 5f2a3e2 -- updater-back
5f2a3e2:updater-back/include/fns/updater_back/updater.h
5f2a3e2:updater-back/src/updater.cpp
5f2a3e2:updater-back/tests/updater_test_download.cpp
```

  dated 观测＝本笔写盘期间（2026-12-07 19:4x）工作树新出现**未入库**的线 B 在途件
  `updater/include/fns/updater/async.h`、`updater/src/async.cpp`、`updater/tests/async_download_test.cpp`
  ＋ `updater/{include/fns/updater/feed.h,src/feed.cpp,tests/feed_test.cpp}` 的未提交改动。
  同一循环改扫工作树即见差异＝`class Updater `/`struct UpdateConfig`/`check_now`/`download_now`/`download_async` 仍全 0，
  但 **`AsyncDownload` 由 0 变 3**（`grep -rl -- AsyncDownload updater/`）＝在途件用了与 v1 **同名**的类型。
  其声明面（`grep -n "^class \|^struct \|^using \|AsyncDownload" updater/include/fns/updater/async.h`）含
  `DownloadDone`／`AsyncDownloadOptions`／`AsyncDownload`／`download_update_async`。
  **本笔不据这些在途件立锚、不判其形**（线 B 地盘）；下文所有标 ③ 的格因此只写「等线 B 裁定」，不预先绑定任一形态。

## 1. v2 侧现测锚（引用锚总表）

| 面 | 锚 | 现测内容 |
| --- | --- | --- |
| 编排入口 | `updater/include/fns/updater/updater.h:22` | `class AutoUpdater` |
| 构造 | 同文件 `:27-31` | `AutoUpdater(UpdaterOptions, std::shared_ptr<HttpClient>, std::shared_ptr<ReleaseStateStore>, std::shared_ptr<const ManifestProfile>, std::shared_ptr<FeedSource>)` |
| 检查 | 同文件 `:36` | `std::expected<std::optional<UpdateInfo>, UpdateError> check_for_updates()` |
| 下载 | 同文件 `:40-42` | `download_update(const UpdateInfo&, std::string_view platform, std::string_view arch, const DownloadProgress& = {}, std::stop_token = {})` |
| 配置 | `config.h:47-66` | `:48 feed_url`／`:49 product`／`:50 channel`／`:51 optional<Version> current_version`／`:52 download_dir`／`:53 state_path`／`:56 Keyring keyring`／`:57 InstallPolicy = DeferredAtStartup`／`:58 auto_download = false`／`:59 poll_interval{0}`／`:62 security_level = Simple`／`:64 headers`／`:66 auth` |
| 安全档 | `config.h:41-44` | `enum class SecurityLevel { Simple, High }` |
| 服务面 | `service.h:69/:75/:86/:90` | `tick()`／`start()`／`quit_and_install()`／`install_pending_at_startup()`（`ServiceOptions` 在 `:29-44`，其中 `:39/:40` ＝ platform／arch） |
| 事件面 | `events.h:22/:30/:97` | `enum class UpdateEventKind`（`:30 Cancelled`）／`UpdateEventBus::subscribe` |
| 补装 | `install.h:52` | `install_pending_at_startup(download_dir, ApplyStrategy&, relaunch_exe, relaunch_argv)` |
| 错误码 | `error.h:22-23/:34/:39-41` | `:22 DowngradeRejected`／`:23 ReplayDetected`／`:34 Cancelled`／`:39 InsecureTransport`／`:40 AuthFailed`／`:41 PackageUntrusted`（`to_string` `:46`） |
| 游标 | `state.h:28-31` | `CursorKey{product, format, channel}`，`:30 format`＝与清单 `format` 同值 |
| 清单认领 | `manifest.h:43-44/:55/:60-66/:69-75` | 只认 `schema==2 && format=="fns-v2"`，`kManifestFormat`，`Artifact{url,sha512_b64,size,platform,arch}`，`UpdateInfo{version,release_seq,channel,notes,artifacts}` |
| 网络契约 | `http.h:54/:58/:62-63/:76/:109` | `class HttpClient`／`get(url)`／`get(url, headers)`／`get_stream(const StreamRequest&, sink, stop)`／`make_system_http_client()` |
| 装链 | `apply.h:20/:26/:32/:39/:41-59/:64/:68/:71/:74/:81` | `ApplyStrategy`／`pre_apply`／`apply`／`make_green_tree_strategy`／`NsisOptions`／`make_nsis_strategy`／`make_app_bundle_strategy`／`make_appimage_strategy`／`apply_update`／`relaunch` |
| 版本 | `version.h:13/:33/:35` | `Version`／`std::optional<Version> parse_version`／`format_version` |
| 密钥 | `keyring.h:16-17/:29/:34/:37/:48` | `KeyPurpose::Manifest`／`SigningKey::public_key_hex`／`class Keyring`／`add`／`verify` |
| electron 别名 | `electron_compat.h:8-19/:36/:41/:53` | 映射注释真源／`kOnNextLaunch`／`installPendingUpdateIfAvailable`／`quitAndInstall` |

## 1.1 dated 重钉（2026-12-07 晚 · 现测 main `bcb3418`）

本文件主体锚钉 `5f2a3e2`（写盘时的 main，仍是 §0 取证的有效基线）。落笔期间主干被并行车道推进 15 笔
到 `bcb3418`（`github/main` 与 `origin/main`〔＝gitee〕同顶，本文件的 `10a166f`／`cad7af4` 已在链内）。
按现测 main 复算后的**位移清单**（余下 §1 各锚逐条重测仍在位）：

| 锚 | 钉 `5f2a3e2` | 现测 `bcb3418` | 成因 |
| --- | --- | --- | --- |
| `CMakeLists.txt` 的 `target_include_directories(fns_updater PUBLIC updater/include)` | `:410` | **`:412`**（`:410` 现为 `updater/src/async.cpp`） | WP-12 把 async 源编进 target |
| `config.h` `security_level = Simple` | `:62` | **`:64`** | `5165508`（12-07 20:55 线 D 可移植性清单笔）在**新 `:62-63`** 插入两行 Windows Authenticode 注释（hunk `@@ -59,6 +59,8 @@`）＝非线 A：线 A 在该头的笔 `982cc05` 改值不改行，不产生位移 |
| `config.h` `AuthChallenge auth` | `:66` | **`:68`** | 同上（＋2） |
| `config.h` 字段区末 | `:66` | `:68` ⇒ §1 的 `:47-66` 读作 `:47-68` | 同上 |
| `option(FENESTRA_ENABLE_UPDATER`／`add_library(fns_updater STATIC` | `:380`／`:382` | **未位移**（仍 `:380`／`:382`） | — |
| `FENESTRA_ENABLE_UPDATER_BACK` 首个 `if` | `:252` | **`:253`**；`updater-back/include` 的 include 行仍 `:271` | — |

复算命令（可直接重跑）：

```
$ git -C /Users/lin/Projects/fenestra show "bcb3418:CMakeLists.txt" | grep -n \
    "option(FENESTRA_ENABLE_UPDATER \|add_library(fns_updater STATIC\|target_include_directories(fns_updater "
$ git -C /Users/lin/Projects/fenestra show "bcb3418:updater/include/fns/updater/config.h" | grep -n "security_level\|AuthChallenge auth"
```

**结论不受影响**：本文件的全部断链判定只依赖「符号在不在 v2 树」与「签名形状」，与上述行位移无关。

## 2. mdpad 调用点 → v2 逐格映射

接入面（`/Users/lin/Projects/mdpad/CMakeLists.txt`）：`:15-17` 未给 `FENESTRA_ROOT` 即 `FATAL_ERROR`；
`:20 set(FENESTRA_ENABLE_UPDATER ON)`（无条件）；`:21 add_subdirectory`；`:26 enable_testing()`（狗粮机要能测）；
`:31` 链 `fns_updater`；`:89-94` 自带 `mdpad_updater_verify_test`（fixture 目录 `tests/fixtures`）。
⇒ 门与 target 名在 v2 **同名保留**（`CMakeLists.txt:380/:382/:410`），断链全在源码半边。

| mdpad 锚（`src/commands.cpp` 除注明） | v1 面 | v2 现测锚 | 档 | 说明 |
| --- | --- | --- | --- | --- |
| `:20-22`（include apply/updater/version） | `fns/updater/*.h` | 路径不变（v2 同名头） | ① | v2 `updater.h:8-13` 已传递包含 config/download/http/manifest/state |
| `:37` `unique_ptr<fns::updater::Updater>` | `Updater` | `updater.h:22` `AutoUpdater` | ① | 即时编译红：v2 `class Updater ` 0 命中 |
| `:130`／`:203` `parse_version` | `version.h(v1):23` `expected<Version,…>` | `version.h:33` `optional<Version>` | ② | `!current`／`*current` 仍成立，但 `.error()`／`to_string(err)` 分支失效：解析失败无错误码可取 |
| `:137` `UpdateConfig cfg` | `updater_back/updater.h:22` | `config.h:47` `UpdaterOptions` | ① | 改名 |
| `:138` `cfg.manifest_url` | v1 `:23` | `config.h:48` `feed_url` | ① | 字段改名；端点形态另见语义差 5 |
| `:139` `cfg.public_key_hex` | v1 `:24` | `keyring.h:29/:34/:37` ＋ `config.h:54-56` | ② | v2 **options 层无该字段**（`grep -rn public_key_hex updater/` 只命中 `keyring.h` 与用例）⇒ 须 `Keyring{}.add({key_id, Manifest, hex})`；`High` 档空 keyring＝`KeyNotFound`；`Simple` 档留空＝按无签名清单处置 |
| `:140` `cfg.current_version = *current` | v1 `:25` `Version` | `config.h:51` `optional<Version>` | ② | 赋值合法，留默认＝不做降级判定 |
| `:142` `cfg.state_file` | v1 `:26` `filesystem::path` | `config.h:53` `state_path`（`std::string`） | ① | 改名＋类型；游标键语义见语义差 6 |
| —（下载落点） | v1 `dest` 参数 | `config.h:52 download_dir` | ② | 成品文件名不再由调用方给（见 `:381/:383` 格） |
| `:144` `make_unique<Updater>(std::move(cfg))` | v1 `:82` 第二参 `unique_ptr<HttpClient>` | `updater.h:27-31` 第二参 `shared_ptr<HttpClient>` | ② | mdpad 走默认实现＝可整体省略；若注入 Fake 需 `make_shared` |
| `:195`／`:373` `check_now()` | v1 `:87` `expected<UpdateInfo,…>` | `updater.h:36` `check_for_updates()` ＝ `expected<optional<UpdateInfo>,…>` | ①＋② | 三层判定：`!info`＝失败／`!info->has_value()`＝**服务端无更新**／有值才是候选。`if (!info)` 单看仍能编译，把「无更新」误报成失败＝静默型，必改判式 |
| `:202`／`:338` `format(info->version)` | v1 `:25` | `version.h:35 format_version` | ① | 函数改名 |
| `:204` `info->version > *current` | — | `updater.h:36` 返回值双层解引用 | ② | `(**info).version`／`info->value().version` |
| `:300`／`:302`／`:315`／`:321`／`:327` `ApplyStrategy` 子类与工厂 | v1 `:17/:23/:27` | `apply.h:20/:26/:32` | ① | `pre_apply`／`apply` **签名逐字相同**⇒`SaveFlushStrategy` 零改动（§19「装链几乎不动」在此格成立） |
| `:333-338` `NsisOptions` 六字段 | v1 `:35-57` | `apply.h:41-59` | ① | 字段名与默认值全同（`silent_args="/S"`、`wait_timeout{0}`、`runner`、`version_probe`） |
| `:339/:342/:345` 三平台策略工厂 | v1 同名 | `apply.h:64/:68/:71` | ① | `make_nsis_strategy`／`make_app_bundle_strategy`／`make_appimage_strategy` 全部同名保留 |
| `:381`／`:383` `download_now(*info, dir/"pkg.exe\|pkg.zip")` | v1 `:91` | `updater.h:40-42 download_update(info, platform, arch, progress, stop)` ＋ `download.h:39-43 DownloadResult` | ①＋② | ①改名；②目标路径参数消失（改 `download_dir`），且**宿主须自探 platform／arch 串**（v2 无自动探测：`grep -rn "current_platform\|platform_of" updater/include` 0 命中），返回从 `path` 变 struct ⇒ `package->path` |
| `:391` `apply_update(*package, flush)` | v1 同名 | `apply.h:74` | ① | 同名单；实参改 `package->path` |
| `:403` `relaunch(target, argv)` | v1 `:87` | `apply.h:81` | ① | 同名单；v1 的单参 deprecated 形（v1 `:90-91`）在 v2 不存在＝mdpad 未用，无影响 |
| `:197/:375/:387/:394/:405` `to_string(...)` | v1 同名 | `error.h:46` | ① | 新增 3 码见语义差 7 |
| `tests/updater_verify_test.cpp:20-22` | include 路径 | 同路径 | ① | — |
| 同文件 `:26-30`（`using UpdateConfig/Updater`） | v1 | `config.h:47`／`updater.h:22` | ① | 即时编译红 |
| 同文件 `:74` `config.current_version = *parse_version(...)` | v1 | `config.h:51` | ② | 同 `:140` 格 |
| 同文件 `:83/:84` 夹具 `manifest-0.3.1.sig`／`manifest-replay-seq3.sig` | v1 信封（`tests/fixtures/` 现存 4 件：两份 `.sig`＋两份 `.payload.json`） | `manifest.h:43-44`＋`error.h:24` | ② | **v2 不认领 v1 清单**＝直接 `UnsupportedSchema`；夹具要换成 v2 谱系（`schema:2`＋`format:"fns-v2"`＋base64 `sha512`＋`files[]`＋`release_seq`），不能只改路径 |
| 同文件 `:107/:136` `format(info->version)` | v1 | `version.h:35` | ①＋② | 改名＋双层解引用 |

mdpad 未用而 v2 新增的格子：轮询／自动下载／事件（`service.h:69/:75`、`events.h:22/:97`、
`config.h:57-59`）与启动补装（`install.h:52`、`service.h:86/:90`）——属可选增量，不是迁移必需。

## 3. mote 调用点 → v2 逐格映射

接入面：`native/CMakeLists.txt:20` `option(MOTE_FENESTRA_SHELL … OFF)`；`:23-24` 在其下
`set(FENESTRA_ENABLE_UPDATER ON CACHE BOOL … FORCE)`；`modules/update/CMakeLists.txt:39`
`target_link_libraries(mote_update_fenestra PUBLIC mote_update fns_updater)`＝**target 名撞车面**
（v2 占用原名 `CMakeLists.txt:382`）。pin＝`tools/release/FENESTRA_REF.txt:4`（`:3` 那句探针宣称见 §5 缺陷）。

| mote 锚 | v1 面 | v2 现测锚 | 档 | 说明 |
| --- | --- | --- | --- | --- |
| `shell/win/updater_win_fenestra_flow.inc:2`（注释） | — | `updater.h:40-42` | ③ | 注释宣称「download_async 流式进度＋取消＋重试」；v2 无异步＝线 B 在途 |
| 同文件 `:41` `fns::updater::AsyncDownload *task` | v1 `:61-74` | 已入库面 0 对应（第 0 节按 HEAD 取证） | ③ | 占位：等线 B 裁定（在途草稿已现同名异形 `AsyncDownload`，见语义差 11 的风险登记）；进度回调可先落 `download.h:26 DownloadProgress`＋`std::stop_token` |
| 同文件 `:61/:63` `download_error_text(UpdateError)` | v1 枚举 | `error.h:14-42` | ② | 同名；`:64` 的 switch **有 `:75 default:`** ⇒ 不编译红，但 `InsecureTransport`／`AuthFailed`／`PackageUntrusted` 落 default＝面向用户「未知错误」，须补文案 |
| 同文件 `:135` `static const Keyring keyring = makeUpdateKeyring()` | v1 同名 | `keyring.h:34` | ① | 无需改 |
| 同文件 `:172` `UpdateConfig config` | v1 `:22` | `config.h:47` | ① | 改名 |
| 同文件 `:174-175` `make_unique<Updater>(std::move(config), make_system_http_client())` | v1 `:82` `unique_ptr<HttpClient>` | `updater.h:27` ＋ `http.h:109` | ② | v2 ctor 收 `shared_ptr`；`make_system_http_client()` 返回 `unique_ptr` ⇒ 需 `std::shared_ptr<HttpClient>(std::move(...))` 或整体省略走默认实现 |
| 同文件 `:176` `AsyncDownload task = updater->download_async(...)` | v1 `:97` | 无 | ③ | 同上占位 |
| 同文件 `:181` `const DownloadResult result = task.wait()` | v1 `:40` `expected<path,…>` 别名 | `download.h:39-43`（struct） | ②③ | v2 `DownloadResult` 变结构体；`result.path` 语义在异步面裁定后才有对应 |
| `shell/win/updater_win_fenestra_net.inc:21` `unique_ptr<HttpClient> client = make_system_http_client()` | v1 `:82` | `http.h:109`＋`updater.h:27` | ② | 同 `:174-175` 格的 shared_ptr 姿势差 |
| `shell/win/updater_win_fenestra_install.inc:7/:18-19` | `NsisOptions`／`make_nsis_strategy`／`apply_update` | `apply.h:41/:64/:74` | ① | 同名同形，装链不动 |
| 同文件 `:50-52` | `make_green_tree_strategy`／`apply_update` | `apply.h:39/:74` | ① | 同上 |
| `shell/win/updater_win_fenestra_download.inc:46/:48` `DownloadOptions` | v1 `:50-57` | 无（异步选项类型） | ③ | 线 B |
| `shell/mac/updater_fenestra_install.inc:5-24` `UpdateErrorText` | v1 枚举 | `error.h:14-42` | ② | `:24 default:` ⇒ 新码静默落 default，补文案 |
| 同文件 `:31` `Keyring`／`:63 AsyncDownload*`／`:103 Updater&`／`:107 UpdateInfo` | — | `keyring.h:34`／③／`updater.h:22`／`manifest.h:69` | ①＋③ | 类型改名与异步格 |
| 同文件 `:115/:122` `DownloadOptions options`＋`options.on_complete` | v1 `:50/:56` | 无 | ③ | 线 B（v2 进度＝`download.h:26` 回调＋`std::stop_token`，无完成回调类型） |
| 同文件 `:128-129` `AsyncDownload task = updater.download_async(std::move(info), package, std::move(options))` | v1 `:97` | 无 | ③ | 线 B |
| 同文件 `:131/:135` `task.wait()`／`== Cancelled` | v1 `:41/:30` | `download.h:39`／`error.h:34` | ②③ | `Cancelled` 同名 |
| 同文件 `:144/:145/:155` | `make_app_bundle_strategy`／`apply_update`／`relaunch` | `apply.h:68/:74/:81` | ① | 同名可用 |
| 同文件 `:188/:190-191` `UpdateConfig`／`make_unique<Updater>(std::move(config), std::make_unique<MacHttpClient>())` | v1 `:22/:82` | `config.h:47`＋`updater.h:27` | ①＋② | 注入形参 `unique_ptr` → `shared_ptr` |
| `shell/mac/updater_mac_http.inc:7/:73/:115-117` `class MacHttpClient final : HttpClient` 的 `get_stream(std::string_view url, sink, stop) override` | v1 `http.h:34-36` | `http.h:76` `get_stream(const StreamRequest&, …)` | ② | **本文件最硬的一格**：v2 无该签名虚函数 ⇒ `override` 找不到覆写目标＝编译红（不是静默退回）。改法：签名换 `const StreamRequest&`（`http.h:28-37`，`url`/`headers`/`on_head`），并按 `http.h:68-74` 契约补 2xx-含-206 判定、`on_head` 回调与「取消后不再调 sink」 |
| `shell/mac/updater_adapters.inc:8-11` `shared_ptr<HttpClient> client = make_shared<MacHttpClient>()` | — | `updater.h:27` | ① | v2 反而**天然匹配**（v1 要 `unique_ptr`，此处已是 `shared_ptr`） |
| `shell/mac/updater_controller.inc:82` `Keyring` | v1 同名 | `keyring.h:34` | ① | — |
| `modules/update-fenestra/src/update_fenestra.cpp:35/:52-55/:61/:79-80/:108` ＋ `include/mote/update_fenestra.h:4/:21/:28/:33` | `Keyring`／`KeyPurpose::Manifest`／`keyring.verify`／`UpdateError` | `keyring.h:16-17/:37/:48`＋`error.h:14` | ① | **整半无需改**（§19 同结论，现测复核）：v2 保留 `add`/`verify`/`KeyPurpose` 同形 |
| `native/tests/update_fenestra_tests.cpp:112/:116/:152/:155/:199-200/:232-235` | `Keyring`／`KeyPurpose` | `keyring.h:34/:16-17/:37` | ① | 同名；夹具若用 v1 信封清单则落语义差 5 |

## 4. 语义差清单（不是纯改名）

1. **「无更新」从错误面挪进值面**：v1 `check_now()`＝`expected<UpdateInfo, UpdateError>`
   （`updater-back/include/fns/updater_back/updater.h:87`）；v2 `check_for_updates()`＝
   `expected<std::optional<UpdateInfo>, UpdateError>`（`updater.h:36`，注释同文件 `:34-35`）。
   只把 `check_now` 改成 `check_for_updates` 的机械替换**能编过但语义失真**（`if (!info)` 之后仍按「有值」用）。
   同版本幂等重取仍返回该条（`state.h:37-38 AlreadySeen`）。
2. **下载不再接收目标路径，改收 platform／arch**：v1 `download_now(info, dest)`（v1 `:91-92`）→
   v2 `download_update(info, platform, arch, progress, stop)`（`updater.h:40-42`）；产物由
   `UpdateInfo.artifacts[]`（`manifest.h:60-75`，`platform`/`arch` 空＝不限）选档，落盘目录取
   `config.h:52 download_dir`，返回值升格为 `DownloadResult{path,bytes,digest}`（`download.h:39-43`）。
   **v2 不提供宿主探测**（`grep -rn "current_platform\|platform_of\|arch_of" updater/include` 0 命中）
   ⇒ 每家必须自带平台串（`service.h:39-40` 同形），这是新增的必需工作项。
3. **清单由单产物升格为多产物、摘要换算法**：v1 `UpdateInfo{url, sha256_hex, size}`（v1 `manifest.h:39-47`）
   → v2 `Artifact{url, sha512_b64, size, platform, arch}`（`manifest.h:60-66`）；
   装后校验／补装复算都用 base64 `sha512`（`install.h:40-41 verify_package_digest`）。
4. **信任根分两档，且 options 层没有裸公钥格**：`SecurityLevel`（`config.h:41-44`）默认
   `Simple`（`:62`）。`public_key_hex` 只在 `SigningKey` 里存在（`keyring.h:29`），
   `UpdaterOptions` 无该字段⇒v1 的单钥写法必须改写成 `Keyring::add`（`keyring.h:37`）；
   `High` 档 keyring 为空＝一律 `KeyNotFound`（`config.h:54-55`），**没有裸公钥兜底**。
5. **v2 不认领 v1 清单**：只认 `schema==2 && format=="fns-v2"`（`manifest.h:43-44`、`kManifestFormat`
   `:55`），旧 v1 清单判为不认领⇒`UnsupportedSchema`（`error.h:24`），
   **绝不按 v2 语义解释旧清单**。因此下游现存的 `.sig` 单产物端点／夹具（mdpad
   `tests/fixtures/manifest-0.3.1.sig`、`commands.cpp:138` 默认 `…/stable/manifest.sig`）
   在 v2 下是**功能级断链**，与编译错误无关。
6. **游标键含 `format`**（`state.h:28-31`，注释 `:25-27`＝Q3 硬要求）：v1 与 v2 的 `release_seq` 各自成谱系。
   ⇒ 迁移时不能「把 `state.json` 原样搬过去」：v2 首次见到的 seq 属新键，不会与 v1 seq 互判重放；
   反过来若把 v1 游标灌进 v2 键，会把 v2 谱系头几版误判成重放。字段名也换：v1 `state_file`→v2 `state_path`。
7. **错误码新增 3 条**（v2 有、v1 无，差集现算）：`InsecureTransport`（`error.h:39`）、
   `AuthFailed`（`:40`）、`PackageUntrusted`（`:41`）。下游凡 `switch (UpdateError)` **带 `default:`**
   （mote `shell/mac/updater_fenestra_install.inc:24`、`shell/win/updater_win_fenestra_flow.inc:75`）
   ⇒ 不编译红但文案落空；凡**不带 default** 的 switch 才会被 `-Wswitch` 钉住（本仓口径见 `error.h:13/:45`）。
8. **`HttpClient` 契约换形**：`get_stream` 首参由 `std::string_view url`（v1 `http.h:34`）变
   `const StreamRequest&`（v2 `http.h:76`，结构 `:28-37` 含 `headers`／`on_head`）；新增带静态头的
   `get(url, headers)`（`:62-66`）与 `AuthChallenge`（`:41-42`）；2xx 语义从「只认 200」放宽到
   「2xx 含 206」（`:69`）。自实现注入且写了 `override` 的下游＝即时编译红（mote mac 那处）。
9. **默认档差异**（Q2 裁决，v1 根本没有这些格子）：`auto_download=false`（`config.h:58`）、
   `poll_interval=0`＝不轮询（`:59`）、`install_policy=DeferredAtStartup`（`:57`，
   即「下载完不动手，下次启动补装后重启」＝electron `onNextLaunch`，别名 `electron_compat.h:36 kOnNextLaunch`）、
   `security_level=Simple`（`:62`）。⇒ 迁移后「什么都不自动发生」是**预期行为**，不是回归。
10. **兼容别名层**：`electron_compat.h`（`:8-19` 是映射真源注释、`:41 installPendingUpdateIfAvailable`、
    `:53 quitAndInstall`）。`quitAndInstall` **成功不返回**（注释 `:51`），且要求宿主先让出单实例锁
    （`:52`）——mdpad 现在的 `release_single_instance()`＋`relaunch()` 手写次序（`commands.cpp:402-403`）
    与该前置同源，可直接对照，不必改姿势。
11. **异步面缺格＝线 B 在途**：v1 的 `download_async`／`AsyncDownload`／`DownloadOptions`／
    `DownloadCompleteCallback` 四件在已入库的 v2（`5f2a3e2` 的 `updater/**`）无任何对应（第 0 节按 HEAD 取证＋正向对照）。
    本表所有标 ③ 的格**留占位，不得据本文件推断改法**。
    **新增风险登记**＝线 B 的在途草稿（未入库）已使用 `AsyncDownload` 这一**同名异形**类型
    （`updater/include/fns/updater/async.h`，第 0 节 dated 观测）：若最终以此名入库，mote 的
    `shell/win/updater_win_fenestra_flow.inc:41/:176` 与 `shell/mac/updater_fenestra_install.inc:63/:128`
    会出现「名字对上了但形状/入参不同」的**撞名型静默风险**——比纯断链更难归因。迁移词落地前，
    该风险只记账，不改锚。

### 4.11.1 dated 追加（2026-12-07 晚 · 线 B 已入库，③ 档改判）

线 B 的异步面已随主干落地（现测 main `bcb3418`，WP-12）＝
`updater/include/fns/updater/async.h`，并已编进 target（`CMakeLists.txt:410` 的 `updater/src/async.cpp`）。
上一条登记的「同名异形」风险**由推测转为实证**，且比推测更温和——撞名损害面只有两处：

| 面 | v1（钉 `5f2a3e2`，`updater_back/updater.h`） | v2（现测 main，`async.h`） |
| --- | --- | --- |
| 入口 | `:97-98` 成员 `download_async(UpdateInfo, filesystem::path dest, DownloadOptions)` | `:88-89` **自由函数** `download_update_async(const AutoUpdater&, const UpdateInfo&, AsyncDownloadOptions)` |
| 句柄 | `:61-64` `struct AsyncDownload{stop_source, future}`＋`wait()` | `:53` `class AsyncDownload`（pimpl，仅移动）：`valid()` `:64`／`done()` `:67`／`cancel()` `:70`／`get()` `:73` |
| 入参 | `:50-57` `DownloadOptions{max_attempts=1, on_progress, on_complete}` | `:35-41` `AsyncDownloadOptions{platform, arch, on_progress, on_done, bus}` |
| 回调类型 | `DownloadProgressCallback`／`DownloadCompleteCallback` | `DownloadProgress`（`download.h:26`）／`DownloadDone`（`async.h:31`，注释 `:30`＝**在工作线程调用**） |
| 命名空间 | `fns::updater_back` | `fns::updater`（`:28`）＝与 mote 现有书写名空间同名，故 `AsyncDownload task` 这类声明行**不改也编得过** |

**新增语义差（原表未列）**：v2 **没有 `max_attempts`**——
`git grep -n "max_attempts" bcb3418 -- updater` 无输出，正向对照
`git grep -c "max_attempts" bcb3418 -- updater-back/include/fns/updater_back/updater.h` ＝ 2。
v2 侧的 `DownloadPolicy{headers, auth, require_https, trust}`（`download.h:32-37`）管鉴权与包体证据，
**不管重试次数** ⇒ mote `shell/win/updater_win_fenestra_download.inc:46` 的 `max_attempts = 3` 无对应物，
要么宿主外层循环自凑，要么明确退化并记 Notes（见 `~/fns-wp8-drafts/fns-wp8-mote-async.md` 第 6 格）。
另两条行为差：v2 析构＝request_stop＋**join**（`async.h:47-48`）⇒「关对话框即弃句柄」会把大包收尾算在析构那一刻；
`cancel()` 只置令牌不等收尾（`:69-70`）。

**本文件所有标 ③ 的格据此改判为 ②（可执行）**，逐格改法不在正文里重写，统一见
`~/fns-wp8-drafts/fns-wp8-mote-async.md`；§5.2 第三条的「未声明」判式对现测 main 已不成立。

**主线补裁（dated 2026-12-07 23:40 · 答线 C 的归属请求）**：`max_attempts` 这条**归下游映射格子，
v2 不加可配重试旋钮**（不立上游 WP）。
- 事实校正：上条「v2 不管重试次数」字面为真、易误读成「不会重试」。现测 v2 **有内部重试**，只是
  **次数不可配**＝`updater/src/download.cpp:24` 的 `kMaxAttempts = 2`、循环体 `:184`、
  **首轮即从盘上 partial 续传**（`:188-189` 把 `use_range` 判为「第 0 次且盘上有可信前缀」，
  `:220-221` 发 `Range: bytes=N-`），次数用尽后按分支出终态（`:291`／`:301`／`:315`／`:326`）。
- 现成载格（不必新建）＝`docs/updater-electron-comparison.md` §6「重试上界」一行（现测 `:162`，
  用例钉「一轮续传＋一轮全量」）与 `code-wiki/08-updater.md` §3「重试／Range／取消检查点／摘要校验
  全部沿用 §4」。`docs/capability-matrix.md:253` 与 `docs/en/capability-matrix.md:315` 的
  「`max_attempts` 无对应格」据此读＝**可配维度取消，不是能力缺失**；跨仓草稿第 6 格请照此措辞
  （不吹牛不贬低）。
- mote `shell/win/updater_win_fenestra_download.inc:46` 的净损失＝**第 3 次尝试**。两种写法都不需上游改动：
  ① 删该字段按 2 次接受；② 宿主外层再调一次——因续传，重调成本＝差额而非整包。**口径提醒**：
  v2 每次调用内部已含 2 个 attempt，宿主若照搬「外层 3 次」最多产生 6 个请求；迁移验收按
  **总请求数**计，别按字段名对译。
- 不做上游旋钮的理由：Q 系裁定「『不兼容』要落成『删代码』，不是『留后门』」＋ v2 公开面最小面原则；
  且 WP-12 的 CI 定账与 Windows 弱网真机取证未收，此时往待关账的 v2 面插一个未验收旋钮＝违序。
  若日后弱网真机账证明 2 次不够，再以那份证据立 WP。
- 边界：本条＝文档面补裁，未动 `updater/` 任何源、未建跨仓 issue、未 push／tag／dispatch。

## 5. 断链复现配方（只读，**本笔不实际执行**，等迁移词）

### 5.1 mdpad 侧：指现顶端＝编译期红

```
cmake -S /Users/lin/Projects/mdpad -B /tmp/fns-wp8-mdpad -DFENESTRA_ROOT=/Users/lin/Projects/fenestra
cmake --build /tmp/fns-wp8-mdpad 2>&1 | head -20
```

预期：**configure 过**（`add_subdirectory` 与 `fns_updater` target 名在 v2 保留，
fenestra `CMakeLists.txt:380/:382/:410`；mdpad `CMakeLists.txt:20-21/:31` 一字不改也能配上）；
首条错误落在编译阶段——

```
/Users/lin/Projects/mdpad/src/commands.cpp:37: error: no type named 'Updater' in namespace 'fns::updater'
```

（只断言行号＝`commands.cpp:37`；列号与措辞随编译器版本变，不作判据。）

依据：mdpad `commands.cpp:21` 的 `#include "fns/updater/updater.h"` 解析到 v2 头，v2 只声明
`AutoUpdater`（`updater.h:22`）；`Updater`／`UpdateConfig`／`check_now` 在 `updater/**` 0 命中（第 0 节）。
后续同一 TU 会继续报 `:137`（`UpdateConfig`）与 `:195/:373`（`check_now`）＝级联，
按 MSVC 级联判例先修 `:37` 再看剩余。测试目标同因（`tests/updater_verify_test.cpp:28-30`）。

补充判据（不是错误但必须记账）：`mdpad/CMakeLists.txt:26 enable_testing()` ⇒ fenestra v2 的
全套 ctest 会注册进 mdpad 构建树；狗粮机的用例账要从 v1 的 `_back`／旧名改按 v2 名重算，
「mdpad 里 fenestra 用例数＝v1 时代的数」不再成立。

### 5.2 mote 侧：pin 一 bump 即撞，且 configure **不会**拦

```
# 现状（不改任何东西）：pin 在 v1 树 ⇒ 全绿
grep -n "" /Users/lin/Projects/mote/tools/release/FENESTRA_REF.txt | sed -n '1,4p'
#   3:# native/CMakeLists.txt 的 API 符号探针在 configure 期拦截版本漂移，这里 pin 保证可复现。
#   4:a2aec74f8357677b6a78bb508d7b59cb20440d70
git merge-base --is-ancestor a2aec74f8357677b6a78bb508d7b59cb20440d70 4809c8e && echo "pin 是 WP-1 改名笔的祖先＝v1 树"
```

把 `FENESTRA_REF.txt:4` 换成 `4809c8e`（或其后任意 sha）后的预期：

- **configure 阶段没有任何拦截**（否定结论，命令＋输出）：

```
$ grep -n "check_c_source_compiles\|check_cxx_source_compiles\|try_compile\|符号探针\|API 符号" \
        /Users/lin/Projects/mote/native/CMakeLists.txt
（无输出，rc=1）
$ grep -n "FATAL_ERROR" /Users/lin/Projects/mote/native/CMakeLists.txt
110:  message(FATAL_ERROR "无法从 VERSION.txt 读取版本号")
```

  `native/CMakeLists.txt` 里唯一 `FATAL_ERROR` 在 `:110`（VERSION.txt 读取），`:21` 只是一句注释，
  `:23-24` 是无条件 `FORCE` 开更新档⇒**漂移要到编译才显形**。⇒ `FENESTRA_REF.txt:3` 与
  `.github/workflows/ci.yml:139`（及 `:143` 读 pin 的 step 的注释）宣称的「configure 期 API 符号探针」**不存在**；
  `ci.yml:175/:185` 把 `MOTE_FENESTRA_SHELL=ON` 显式打开⇒CI 会编在 v2 头上。
- 首条编译红落点（按 TU 顺序，任选先编译者）：
  - `shell/mac/updater_mac_http.inc:115-117`——`get_stream(std::string_view, …) override`
    在 v2 无对应虚函数（`http.h:76` 首参是 `StreamRequest`）＝`marked 'override' but does not override any member functions`；
  - `shell/win/updater_win_fenestra_flow.inc:172`／`shell/mac/updater_fenestra_install.inc:188`——
    `fns::updater::UpdateConfig` 未声明；
  - `shell/win/updater_win_fenestra_flow.inc:176`／`shell/mac/updater_fenestra_install.inc:128-129`——
    `AsyncDownload`／`download_async` 在钉住的 fenestra 树（HEAD `5f2a3e2`）里未声明（③档，等线 B；
    若线 B 以同名异形入库，此格改判「编得过但形状错」，归因方式变，见语义差 11）⇒ 红。
- `modules/update-fenestra/**` 与 `native/tests/update_fenestra_tests.cpp` 的 `Keyring`/`KeyPurpose`/`verify`
  半边**不红**（v2 同形，第 3 节）⇒ mote 的红集中在「取清单＋下载＋注入 HTTP」半边，与 §19 结论一致。

### 5.3 回退姿势（两侧通用，非零改动）

`-DFENESTRA_ENABLE_UPDATER=OFF -DFENESTRA_ENABLE_UPDATER_BACK=ON`（fenestra `CMakeLists.txt:250-253`，
BACK 默认 `OFF`）回到 v1 行为，但 include 路径与命名空间必须同步改回 `fns/updater_back/*`／
`fns::updater_back`（`updater-back/include/fns/updater_back/updater.h:20`，头目录 `CMakeLists.txt:271`），
且 mote `modules/update/CMakeLists.txt:39`、mdpad `CMakeLists.txt:31/:91` 链接的 target 名要改 `fns_updater_back`。
⇒ **回退不是开关一拨就好**，两家各自的接入笔都要覆盖这条，否则回退档直接编不过。

## 6. 迁移拆单（三档，正文已落 `/tmp` 等词，**不落库、不建跨仓 issue**）

档位定义：**①**＝改名可机械替换（旧名 0 命中即完成）；**②**＝需改调用姿势（判式／参数形态／契约覆写／夹具谱系）；
**③**＝需等线 B（异步面裁定，本笔不推改法）。

| 单 | 仓 | 档 | 范围（本文件锚） | 正文草稿 |
| --- | --- | --- | --- | --- |
| WP8-M1 | mdpad | ① | 第 2 节全部 ① 格：`Updater`／`UpdateConfig`／`check_now`／`format`→`format_version`／`manifest_url`→`feed_url`／`state_file`→`state_path` | `/tmp/fns-wp8-mdpad-rename.md` |
| WP8-M2 | mdpad | ② | 第 2 节 ② 格＋语义差 1/2/3/4/5/6：三层判式、`download_update` 与 platform/arch 自探、`package->path`、`Keyring` 登记、夹具换 v2 谱系、游标键 `format`、狗粮机 ctest 名账 | `/tmp/fns-wp8-mdpad-callsite.md` |
| WP8-M3 | mdpad | ③ | **无 ③ 格**（mdpad 只用同步 `download_now`）＝本单不需要；若将来要进度条／取消再并回线 B 结论 | `/tmp/fns-wp8-mdpad-async.md`（只记「0 格」结论，避免后续误判为漏项） |
| WP8-T1 | mote | ① | 第 3 节 ① 格：`Updater`／`UpdateConfig`、装链与 `Keyring` 半边确认零改动、`updater_adapters.inc:8-11` 的 `shared_ptr` 反而匹配 | `/tmp/fns-wp8-mote-rename.md` |
| WP8-T2 | mote | ② | `updater_mac_http.inc:115-117` 的 `get_stream` 契约重写（最硬）、`flow.inc:174-175`／`net.inc:21` 的 `shared_ptr` 注入、`DownloadResult` 取 `.path`、两处 `UpdateError` switch 补 3 码文案（语义差 7）、platform/arch 自探 | `/tmp/fns-wp8-mote-callsite.md` |
| WP8-T3 | mote | ③ | `flow.inc:2/:41/:176/:181`、`mac:63/:107/:115/:122/:128-129/:131`、`win_download.inc:46/:48`＝`download_async`／`AsyncDownload`／`DownloadOptions` 全家；**等线 B 裁定，不得先行改法** | `/tmp/fns-wp8-mote-async.md` |
| WP8-T0 | mote（缺陷记账，非迁移项） | — | §5.2 的否定结论：`native/CMakeLists.txt` 无 configure 期符号探针，而 `FENESTRA_REF.txt:3` 与 `ci.yml:139/:143` 宣称其存在⇒漂移要到编译才显形 | `/tmp/fns-wp8-mote-probe-doc.md` |
| WP8-D1 | dev_card_cpp／devcard2 | ①＋② | 两家 pin 均在 `4809c8e` 之前（现测 `3458fef`／`4d82027`）⇒只在抬 pin 时兑现；源件数 2／10（第 0 节命令）；逐格表按本文件 §2 同构套用 | 本笔**不出正文**，§19 已盘；待抬 pin 词另笔 |

拆单纪律：每单一笔＝该仓自有门禁全绿＋真机端到端一次＋**回退姿势（§5.3）实测一次**（§19 验收判据）；
③ 档不与 ①／② 混笔——线 B 未裁就动异步格＝把裁定权让给下游。

### 6.1 dated 追加（2026-12-07 晚）

- **`/tmp` 正文已失**：本笔原按任务口径把七份跨仓正文写在 `/tmp/fns-wp8-*.md`，稍后实测**全不在场**
  （同轮的 `/tmp/wp8-audit` 审计脚本亦不在；线 D 的清理台账只列了它自己的 21 件，未含本车道件＝归属未明）。
  ⇒ 正文真源改放 **`/Users/lin/fns-wp8-drafts/`**（不易被 `/tmp` 清扫波及），`/tmp` 下同名副本仅作便利，
  **不得当唯一存处**。上表「正文草稿」列的 `/tmp/...` 路径按同名替换到该目录读。
- 同目录另存 `check_anchors.py`＝本文件的锚点门（`python3 check_anchors.py HEAD`，现测
  `checked=65 problems=0`；按 `5f2a3e2` 跑则 `async.h` 报 MISSING，正确反映该头在旧 pin 不存在）。
- **档位变动**：线 B 已入库（§4.11.1）⇒ 上表 **WP8-T3 由 ③ 改判 ②**，「等线 B 裁定」不再成立；
  WP8-M3 的「0 格」结论经复核仍成立（mdpad 只有同步 `download_now` 两处）。拆单纪律里「③ 档不混笔」
  一句对 mote 已无适用对象，保留给未来（如 electron 兼容层再扩面）。

## 7. 结论边界（不得据本文件推断的事）

- 本文件**只读**：未执行 §5 任何配方（含 `cmake` 配置与构建），未改 mdpad／mote／xiaotu／relayup／devcard 任何工作树。
- 「编译红」结论来自符号 0 命中与签名比对，**不是**实跑日志；首次实跑必须同轮落 per-file 差异（迁移词后）。
- 「异步面不存在」钉的是**已入库的 `5f2a3e2`**（第 0 节含正向对照），＝线 B 未入库的现况，非设计承诺；
  本文件所有 ③ 格在线 B 裁定落地后需重写。
- **共享工作树并发**：本笔写盘期间 `updater/**` 与 `updater/tests/**` 有线 B 的未提交改动与未跟踪新件
  （清单见第 0 节 dated 观测）；本笔未碰它们、未 `git add` 它们，也**不据其内容改任何锚**。
  若线 B 先入库，本文件 ③ 格与 §5.2 的「未声明」判式需按新 HEAD 重算。
- 他仓 HEAD／pin 均为 2026-12-07 现测；引用前重跑第 0 节命令，勿凭本文件断言当前值。
- fenestra 侧 `5f2a3e2` 的 **CI 定账未收**（见 §22 与本仓记忆档），本文件不构成任何绿账主张。

## 8. dated 覆写（2026-12-07 晚 · 收笔后主干推进）

- 上一条「`5f2a3e2` CI 定账未收」已被后续覆写：线 D 把链推进到 `bcb3418`，本笔**自行复算**三面＝
  run `47834586279`(CI)／`47834586301`(Release)／`47834586328`(docs) 均 `completed/success` 且 `head_sha` 逐字为
  `bcb3418…`，两侧 0 个 tag 指向该 sha（`git ls-remote --tags` 计数 0／0）。per-job 明细与 publish=skipped
  的步级取证归线 D 台账，本文件不重复主张。**本文件仍不构成任何绿账主张**——它只主张符号与签名事实。
- §0 的「异步面现况」与 §4 第 11 条的「等线 B」两句，按 §1.1／§4.11.1 的 dated 追加读；
  原文保留只为留取证时点，不作现况引用。
- §6 的 `/tmp` 正文路径按 §6.1 改读 `/Users/lin/fns-wp8-drafts/`（原 `/tmp` 件已被清扫，归属未明）。
- 本笔全程未执行 §5 任何配方、未改任何他仓工作树、未建跨仓 issue、未 push、未 tag。
