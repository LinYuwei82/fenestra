# fns_updater 推倒重建方案：旧档转备用 ＋ electron 形 × 签名心 的新更新器

> 状态：**已批准（2026-12-07 主轴认可＋§11 四点裁决落档）／WP-0 实施中**（先设计后实现；本文件批准前不动代码／不 `git mv`）。
> 来源：2026-12-07 会话四条裁决——① 信任根不降级（保留 Ed25519 信封＋`release_seq`，只照搬 electron 的**形态**）；
> ② 旧模块改名 `fns_updater_back`，可编译但默认 OFF；③ 首轮范围＝feed＋事件流＋自动下载/退出安装＋多产物，
> **不做** blockmap 字节差量、**不做** GitHub/S3 provider 生态；④ **不考虑兼容性**（仅狗粮、无客户），
> 下游 mdpad／mote 随新模块迁移，不要求保住旧调用点。
> 体例对齐 `docs/updater-win-apply.md` 与 `docs/updater-electron-direction.md`（裁决 D1…Dn，工包 WP-x）。
> 行号锚点对 main `f683412` 逐条实测复核。

## 1. 目标与边界

**一句话**：把 `updater/` 整块转为冻结备用的 `fns_updater_back`，另起一个**按 electron-updater 的使用手感
从零写**的 `fns_updater`——`AutoUpdater` 对象＋事件流＋自动下载＋退出安装＋多产物 feed；
但清单仍是**我们的签名信封**，信任根一格不动。

**明确不做**：

- **不做 blockmap／字节级差量**：前提仍不成立（旧落盘纪律是失败即删、装完不留参照物），且复用系统 WebView 的包体
  在几百 KB～几 MB 量级，省下的带宽接近零、换来的却是全模块最大的一处解码器攻击面。重开条件：某狗粮应用交付包
  实测 ≥ 50 MB，或带宽受限下发面成为一等需求。
- **不做 provider 生态**：首轮只有 `HttpFeedSource`（URL 直连）。provider 做成可插拔接口即可，不内置 GitHub/S3/Keygen。
- **不新增「通道可信」档**：不接受裸 `latest.yml` 作为客户端真源；electron 字段语义只作为**信封内 payload 的字段命名**
  与**发布链输入格式**存在（见 D4）。
  > dated 覆写（2026-12-07 · 定调第二阶）：本条的「不吃 `latest.yml`」已被用户「降维兼容」定调的第二阶要求覆写＝
  > 客户端**读** `latest.yml`（WP-10，§21）。覆写的只是「读得到」这一格；「裸 yml 不构成新的可信档」的原意仍在——
  > 读取面只在 Simple 档的「无信封」分支生效、恒要求 HTTPS、且身份判定/渠道/游标一格不绕（§21 的接入面用例）。
- **不保留 v1 的 `[[deprecated]]` 重载与兼容闸门**：既然不要兼容性，`apply_update(package)`／`relaunch(exe)`
  单参重载在新模块里**不存在**，`scripts/check_deprecated_apply.py` 的豁免面随之重写（见 §7）。

## 2. 现状盘点（证据，main `f683412`）

| 事实 | 锚点 |
| --- | --- |
| target 与门都在根 CMake（**无** `updater/CMakeLists.txt`）：`option(FENESTRA_ENABLE_UPDATER … OFF)` ＋ `add_library(fns_updater STATIC …14 TU…)` ＋ `PUBLIC fns_crypto fns_http` | `CMakeLists.txt:233`、`:235-253`、门尾 `:360` |
| **改名会打断默认构建的四类未门控耦合**：`fns_crypto`（恒构建）直接编 `updater/third_party/tweetnacl/tweetnacl.c`、`updater/src/tweetnacl_randombytes.cpp`、`updater/src/signature_tweetnacl.cpp`，并把 `updater/include` 设为 PUBLIC 包含目录 | `CMakeLists.txt:59-64` |
| 内核直接吃更新器头：`src/kernel/plugin_signature.cpp:15` 含 `fns/updater/signature.h`；`plugin_signature_test`／`plugin_install_test`／`plugin_host_test`／`plugin_host_reload_test` 链 `fns_crypto` 并用同一头 | `src/kernel/plugin_signature.cpp:15`；`tests/`（四件） |
| 未门控测试借用更新器目录里的服务器桩：`http_commands_test` 编 `updater/tests/local_http_server.cpp`（并 `namespace server = updater_test;`）、`leak_probe` 用 `updater_test::LocalHttpServer` | `CMakeLists.txt:877-882`、`tests/http_commands_test.cpp:47`、`:1536-1540`、`examples/leak_probe/main.cpp:271-276` |
| **发布签名工具在更新器门内**：`add_executable(fns-sign …)` ＋ `PRIVATE updater/src` ＋ `target_link_libraries(fns-sign PRIVATE fns_updater)` | `CMakeLists.txt:355-358` |
| 发布链三处依赖 fns-sign 存在：`cli_release_exec` 测试仅在 `if(TARGET fns-sign)` 下注册；`release.yml` 在 publish 作业里 `--target fns-sign` 并以 `--signer build-sign/fns-sign` 调用 | `CMakeLists.txt:1020-1028`；`.github/workflows/release.yml:470-471`、`:491` |
| 门控引用面：`FENESTRA_ENABLE_UPDATER` 共 **31 处／17 件**（CMake 5 处、presets 1、ci.yml 2、release.yml 4、README/api/code-wiki/设计稿/证据 harness 若干） | `CMakeLists.txt:233,234,1372,1384,1465`；`CMakePresets.json:30`；`ci.yml:43,122`；`release.yml:135,245,325,470` |
| 字符串 `fns_updater` 共 **66 处／20 件**（其中 CMakeLists 18 处，其余为文档／历史证据日志） | grep 计数（历史证据 13 个 `docs/evidence/` 目录属**只读存档**，不随改名重写） |
| 更新器测试矩阵 12 项（`updater`／`apply`／`pe_detect`／`nsis_verify`／`relaunch_win`／`http`／`http_body`／`http_stream`／`sign`／`channel`／`keyring` ＋ e2e `update_smoke`） | `CMakeLists.txt:261-352`、`:1372-1376`、`:1465-1467` |
| 代码量：公开头 670 行／10 件，实现 2582 行／18 件 | `updater/include/fns/updater/`、`updater/src/` |
| 真实下游只有两家：**mdpad**（`CMakeLists.txt:20,31,91`＋`src/commands.cpp:195/373/381`＋`tests/updater_verify_test.cpp`）与 **mote**（`native/CMakeLists.txt:21-24`＋`shell/win/updater_win_fenestra_flow.inc:41/61/135/172-181`，用到 `download_async`/`AsyncDownload`/`Keyring`/`make_system_http_client`/`NsisOptions`）。两家都走 `add_subdirectory(${FENESTRA_ROOT})` **吃活工作树**，不是 pin 住的 submodule ⇒ 改名当天它们的构建即红 | 实测 grep |
| **xiaotu-inventory 不链 fenestra 更新器**（无 `fns/updater` include、无 `fns_updater` 目标引用）——旧盘点把它算作受影响面，本轮勘正为**不受影响** | `xiaotu-inventory/` grep 0 命中 |
| 契约正文分布：`README.zh-cn.md:536-542`＋`:559-680`、`docs/api.md:556-584`、`docs/en/api.md:1359-1422`、能力矩阵中英对偶、`docs/external-events.md` 6 处、`code-wiki/` 4 对镜像件、`docs/cpp-desktop-framework.html:1549` | 逐件 grep |
| 闸门硬编路径：`check_deprecated_apply.py` 豁免 `updater/tests/apply_test.cpp:18` 与 `updater/third_party/:22` 并按 v1 签名正则；`check_line_limit.py:13` 豁免 `updater/third_party/`；`gen_sbom.py:12` 把 `updater/third_party` 列为依赖根 | 三脚本原文 |
| 仓内**无** `_back`／`_legacy`／`_compat` 命名先例；现有「留着但不参与默认构建」的先例只有门默认 OFF（`FENESTRA_ENABLE_{FUZZING,BENCH,SOAK,SQLITE,UPDATER}`） | grep 0 命中 |

## 3. D1 · 先把共用件从中立化，再改名（顺序硬约束）

`updater/` 目前既装「更新器」又装「被内核与未门控测试借用的密码学／测试桩」。若直接 `git mv updater updater-back`，
红的是**默认构建**和 `http_commands_test`／`leak_probe`／四个 plugin 测试，而不是更新器自己——这会把一次改名变成全矩阵红。
因此第一步（WP-0）只做搬迁，不改任何行为：

- 密码学件迁入中立目录 `crypto/`：`updater/third_party/tweetnacl/` → `crypto/third_party/tweetnacl/`；
  `updater/src/{tweetnacl_randombytes,signature_tweetnacl}.cpp` → `crypto/src/`；
  `updater/include/fns/updater/signature.h` → `crypto/include/fns/crypto/signature.h`。
  `fns_crypto` 源路径与 PUBLIC 包含目录改指 `crypto/include`（`CMakeLists.txt:59-64`），
  同批改写 `src/kernel/plugin_signature.cpp:15` 与四个 plugin 测试的 include。
  命名空间由 `fns::updater::{verify_ed25519,sign_ed25519,encode_hex,decode_hex}` 改为 `fns::crypto::…`。
- 测试桩迁出：`updater/tests/local_http_server.{h,cpp}` → `tests/support/local_http_server.*`，
  命名空间改 `fns_test_support`，同批改 `tests/http_commands_test.cpp:47` 与 `examples/leak_probe/main.cpp:271-276`。
- 脚本豁免面同批跟上：`check_line_limit.py:13`、`check_deprecated_apply.py:22`、`gen_sbom.py:12` 的 `updater/third_party/`
  改 `crypto/third_party/`（**结构修法，不加抑制开关**）。

> WP-0 单独成笔、单独推：判据是「默认构建＋全 ctest 与改名前逐条同集」，更新器行为零变化。这样改名笔的红只可能来自改名本身。

## 4. D2 · 旧档改名（`fns_updater_back`）

- 目录 `updater/` → `updater-back/`，头 `include/fns/updater/*` → `include/fns/updater_back/*`，
  命名空间 `fns::updater` → `fns::updater_back`（新模块独占 `fns::updater` 这个名字，避免两套语义同名）。
- 目标 `fns_updater` → `fns_updater_back`；门 `FENESTRA_ENABLE_UPDATER` → **新模块占用原名**，
  旧档另起 `FENESTRA_ENABLE_UPDATER_BACK`（默认 OFF）。
- 12 项旧测试**全部保留并继续可跑**（ctest 名加 `_back` 后缀，避免与新模块用例名撞车）——这是「备用件仍然活着」的代价，
  也是新模块回归时的对照组。
- **fns-sign 暂留旧语义**：WP-1～WP-5 期间 `fns-sign` 继续链 `fns_updater_back` 并产 v1 信封，
  只是把它从更新器门里搬进自己的门 `FENESTRA_ENABLE_SIGN`（默认 ON，供 `release.yml` 与 `cli_release_exec` 用）。
  理由：中途任何一刻发布链都必须能签能发，不能把 `release.yml:470-491` 打红。切换到新 feed 在 WP-6 一次性完成。
- `docs/evidence/` 里 13 个历史证据目录**不改写**（它们是对当时那次运行的记录，含旧名与旧行号）；
  刚提交的 `docs/updater-electron-direction.md` 的行号锚会在改名后全部失效 ⇒ 在 WP-1 同笔给它追加 **dated 勘误段**
  （历史段落不改写，只追加「旧锚按现树换算」的说明，沿用 `docs/updater-win-apply.md:168-173` 的翻根勘误体例）。

## 5. D3 · 新 `fns_updater` 的形态（electron 形 × 签名心）

新模块**不复用** `updater.cpp` 的编排代码，只复用中立库（`fns_crypto`／`fns_http`／kernel 传输层）。
首轮 TU 划分（每件都要在 500 行门内，`scripts/check_line_limit.py:14`）：

| 头／TU | 职责 | 对应 electron 概念 |
| --- | --- | --- |
| `config.h` `UpdaterOptions` | feed URL、渠道、当前版本、keyring、状态存储、`auto_download`／`poll_interval`／`install_policy` | `autoUpdater` 构造期配置 |
| `feed.h` `FeedSource`＋`HttpFeedSource` | 取信封、解析 v2 清单（字段名对齐 electron：`version` / `files[]` / `path` / `sha512` / `size` / `releaseNotes` / `channel`） | `latest.yml` 提供方 |
| `events.h` | 事件枚举 `Checking / UpToDate / Available / DownloadProgress / Downloaded / Applying / Applied / Error` ＋ `subscribe()` 句柄 | `checking-for-update`／`update-available`／`download-progress`／`update-downloaded`／`error` |
| `updater.h` `AutoUpdater` | `check_for_updates()` / `download_update()` / `quit_and_install()` 三个动作型入口 | `checkForUpdates` / `downloadUpdate` / `quitAndInstall` |
| `service.h` `UpdaterService` | 轮询＋指数退避＋抖动＋**单飞**、自动下载、退出安装策略、错误抑制 | `autoDownload` / `autoInstallOnAppQuit` |
| `download.h` | 流式下载、**断点续传**（`Range`＋按目标摘要键控的 `.partial`）、进度语义、取消 | 差量的替代收益面 |
| `apply.h` | `ApplyStrategy` 四件（NSIS／绿色整树／`.app` bundle／AppImage）＋ `relaunch(exe, argv)`，行为照 v1 语义重写 | Squirrel/NSIS 移交安装器 |
| `manifest.h`／`keyring.h`／`state.h`／`error.h`／`version.h`／`channel.h`／`http.h` | 信封与顺序纪律、多密钥、游标、错误码 | electron **没有**的那一格（信任根） |

**顺序纪律与 v1 完全一致，且仍是硬约束**：取信封 → Ed25519 验签 → 解析 → `release_seq`／渠道／版本判定 →
下载（流式校验＋原子落盘）→ 显式 apply → relaunch。校验仍是编排内部步骤，**不**提供可单独调用的公共 API。

**行为默认值**（这是「从零」真正能获得的东西——v1 的「纯手动」契约可以正式改写）：
`auto_download = true`、`poll_interval = 24h`、`install_policy` 见 §9 Q1；
旧 README 那句「不包含自动轮询，也不执行安装器」（`updater/include/fns/updater/updater.h@654efc2:76` 与
`README.zh-cn.md:554`）在新模块里作废，改写成新契约（WP-7）。

## 6. D4 · 新 feed 与发布链

- payload 仍是 `{"payload","signature"}` 统一信封，`payload` 里新增 **`files[]` 多产物**
  （`role = package | resources`，各带 `path`/`sha512`/`size`）与 `releaseNotes`；单产物旧清单在 v2 下不再被新模块认领。
- 摘要维度补 **`sha512`**（实现进 `crypto/`，与 `sha256.cpp` 同规格＋自带向量用例），
  客户端按字段声明的算法分派，不再有「清单里只有 64-hex sha256」的硬假设。
- `fns-sign` 补 `key_id` 输出（v1 至今不写 `key_id`，多密钥轮换等于空转），并把 v2 清单生成搬进
  `scripts/gen_release_manifest.py`；`--from-latest-yml` 作为**发布链侧**输入（PyYAML 只在 Python 一侧，客户端零新解析器）。
- 发布链其余环节不动：`release.yml` 的 publish 门 0（`vars.FNS_PUBLISH_APPROVE`）、Gitee 正文同步件、npm 发布判据
  都按现状态保持；本方案**不含任何发布/tag 动作**。

## 7. D5 · 门禁与 CI 同步（改名不是只改 CMake）

| 面 | 现值 | 本轮改法 |
| --- | --- | --- |
| `scripts/check_deprecated_apply.py` | 豁免 `updater/tests/apply_test.cpp`、按 v1 单参重载正则扫 `updater/` | 新模块无重载 ⇒ 闸门作用域改指 `updater-back/`（或直接删除该门并留 dated 说明），**不放宽到新模块** |
| `scripts/check_line_limit.py:13`／`gen_sbom.py:12` | 豁免／依赖根写死 `updater/third_party/` | 随 WP-0 改 `crypto/third_party/` |
| `ci.yml:41-43`（windows build-pack）／`:122`（unix） | `-DFENESTRA_ENABLE_UPDATER=ON` 编 v1 | 默认编**新**模块；另在 windows build-pack 同一步追加 `-DFENESTRA_ENABLE_UPDATER_BACK=ON` 跑旧 12 项，保证旧档「可编译」不是一句空话 |
| `CMakePresets.json:30`（`ci-windows-pack`） | 带 updater ON | 同批改 preset，避免 CI 与本地预设漂移 |
| `release.yml:135/245/325/470-471/491` | 三平台 build-rel 开 updater ＋ publish 作业签 fns-sign | WP-1～WP-5 期间继续指旧档（发布链不断）；WP-6 切 v2 清单与 `fns-sign` 新语义，切完立刻跑一次 dispatch 演练验证签名链 |
| 体积门 `scripts/check_binary_size.py` | 默认构建不含更新器（门 OFF） | 不变；新模块同样在 `FENESTRA_ENABLE_UPDATER` 门内，默认零体积增量 |

## 8. 工包分解（批准后按此序执行）

| WP | 内容 | 依赖 | 收口判据要点 |
| --- | --- | --- | --- |
| **WP-0** | 共用件中立化（tweetnacl／signature.h → `crypto/`；`local_http_server` → `tests/support/`；三脚本豁免面） | 无 | 默认构建＋全 ctest 用例集与改名前**逐条同集**；更新器零行为变化；`fns::updater` 里不再有密码学原语声明 |
| **WP-1** | 改名笔：`updater/` → `updater-back/`、target／option／12 测试／66 处字符串／31 处门引用；`fns-sign` 独立出门；`updater-electron-direction.md` dated 勘误 | WP-0 | 两侧推平后 CI 三面绿；旧档 `-DFENESTRA_ENABLE_UPDATER_BACK=ON` 全 12 项仍 Passed；`grep -rn "fns/updater/"` 在 `updater-back/` 内 0 命中 |
| **WP-2** | 新骨架：`config.h`／`error.h`／`version.h`／`channel.h`／`http.h` ＋ 空 `AutoUpdater` ＋ CMake target 落回原名 | WP-1 | 默认 OFF、开门即编译通过；每件 TU ≤500 行；错误码表与文案有对应用例 |
| **WP-3** | 信任根：v2 信封解析＋`keyring`（`KeyPurpose`+`key_id`）＋`state`（游标幂等）＋顺序纪律 | WP-2 | 「签名不过 ⇒ profile 永不被调用」反向锚；同 seq 同版本放行／同 seq 异版本 `ReplayDetected` 两条用例；`fns-sign` 产 `key_id` 后客户端读通 |
| **WP-4** | feed＋下载：`HttpFeedSource`、`files[]` 多产物、`sha512` 算法维度、流式下载＋**断点续传**（`Range`／`.partial` 键控／传输失败留、校验失败删） | WP-3 | 四条续传用例（206 续、忽略 Range 回 200 全量、坏前缀 `HashMismatch` 且 partial 被删、416 边界）＋对应变异锚各一条；`Content-Range` 解析进 fuzz 面 |
| **WP-5** | 事件流＋`UpdaterService`（轮询／退避／单飞／自动下载）＋ `ApplyStrategy` 四件＋`relaunch` | WP-4 | 事件序列断言（进度末次必在校验与落盘之后）；`pre_apply` 返回 false ⇒ `Cancelled` 且保留包；relaunch argv 往返用例；退出安装按 Q1 选定档落三平台真机各一条 |
| **WP-6** | 发布链切 v2：`gen_release_manifest.py` 出 `files[]`/`sha512`/`releaseNotes`、`--from-latest-yml` 输入、`fns-sign` 新语义、`tools/cli` release 段游标来源同步 | WP-4（字段面） | 同一份 electron `latest.yml` 经发布链产出**可验签**清单；`cli_release_exec` 与 `release.yml` dispatch 演练绿；旧 v1 清单被新模块明确拒绝（`UnsupportedSchema`），不静默放行 |
| **WP-7** | 文档与能力矩阵收口（中英对偶） | WP-2…WP-6 | `check_docs_i18n_parity.py` 绿；「不包含自动轮询」改写为新契约；新模块每格能力按「未验证」起账，逐条补真机才升档 |
| **WP-8** | 下游迁移（mdpad／mote 各一笔＋真机验收） | WP-5（＋WP-6 若走新 feed） | 跨仓影响**另立跟踪 issue 只放指针**，不在本仓复制正文；`updater-electron-direction.md` 里 xiaotu 不受影响这条同步勘正 |

拆 issue 纪律：一个 WP 一个 issue；发布／tag 判据一律不进这些 issue（等明示词）；
WP-0 与 WP-1 **必须分两笔推**，中间不留混合态。

## 9. 待你裁的四点（批准本稿时一并裁定）

> **本节四点已由 §11 裁决轮（dated 2026-12-07）定档，以 §11 为准**；原问保留不改写，供后续复核对照。
1. **Q1 `install_policy` 默认档**（新模块无兼容包袱，这是纯产品选择）：
   a) `ApplyThenExit`——点退出才装；b) `Relaunch`——装完直接重启；
   c) **`DeferredAtStartup`**——退出路径不装，下次启动早期补装后重启一次。
   事实约束：macOS/Windows 的退出与 `WM_QUERYENDSESSION` 可取消，**Linux 会话结束/SIGTERM 只收得到最终通知**，
   所以只有 c 在三平台都能兑现承诺；本稿倾向 c，但默认值由你定。
2. **Q2 轮询与自动下载是否真开**：`auto_download = true` ＋ `poll_interval = 24h` 是 electron 的手感，
   也是框架第一次让更新在后台发生。要不要更保守（默认不轮询，宿主显式开）？
3. **Q3 schema 号**：新清单叫 `schema: 2`（延续 v1 谱系、旧客户端可明确拒绝）还是换 `format` 字段开新谱系？
   本稿倾向前者，理由是 `UnsupportedSchema` 这条错误码已在，拒绝路径有现成用例可循。
4. **Q4 旧档 CI 档位**：`fns_updater_back` 的 12 项测试是**每轮全矩阵跑**（windows＋unix 两侧），
   还是只在 windows build-pack 跑一档？前者更保险，后者省 CI 时间。本稿按后者写（§7 表），若你要前者我改表。

## 10. 风险与回退

- **最大风险不是新模块写不好，是中途把发布链打红**：`fns-sign` 现居更新器门内且被 `release.yml` publish 作业直接点名
  （`:470-471`、`:491`），所以 WP-1 必须先给它独立门、WP-6 才切语义。任何把两步合并的写法都会出现
  「main 上签不出清单」的窗口。
- **默认构建被打红的风险**由 WP-0 消除（tweetnacl／测试桩先中立化）。
- **狗粮应用中断风险**：改名后 mdpad／mote 对 fenestra 活工作树的构建立刻红（它们不是 pin 的 submodule）。
  回退姿势：`updater-back` 全量可编（默认 OFF，开 `_BACK` 门即回到 v1 行为），mdpad 可临时切回旧 fenestra 提交构建；
  本方案不含 mdpad 重发版动作，等发布词。
- **能力矩阵归零**：新模块首轮一律「有实现＋单测，无真机验收」，v1 攒下的 mdpad 真机 0.1.0→0.2.0 PASS
  这类证据**不能移接到新模块名下**，只能作为旧档证据保留。

## 11. 裁决轮（dated 2026-12-07，本节为准）

> 授权口径：主轴认可；Q1–Q4 按下述定档；并要求「不兼容落成删代码」「WP-0/WP-1 各自独立可回退 commit」。
> 用户明示「不用等回复，从头到尾执行」——本稿其余处不再另问，执行中遇到的新分叉按「仅狗粮、无客户」取更严的一档，
> 事后在此追加 dated 记录。**发布／tag 仍需明示词**，不在授权范围内。

### 11.1 Q1–Q4 定档

- **Q1 安装落点**：默认 `DeferredAtStartup`——退出路径一行安装代码都不做，包留本地，下次启动早期补装后重启一次。
  策略集三档，命名与平台可承诺范围如下（写进 `README.zh-cn.md` 自动更新章与 `docs/api.md`，不得只留在代码注释里）：

  | 策略 | 语义 | macOS | Windows | Linux |
  | --- | --- | --- | --- | --- |
  | `DeferredAtStartup`（默认） | 退出不装，下次启动补装＋重启一次 | 可 | 可 | 可 |
  | `ImmediateOnQuit`（可选，即原「点退出才装」档） | 退出前装完再正常退出 | 可（Cmd+Q 可取消） | 可（另覆盖可取消的 `WM_QUERYENDSESSION`） | **不可承诺**：会话结束／SIGTERM 只收得到最终通知 |
  | `RelaunchNow` | 装完直接重启，把「退出」变「重启」 | 需宿主先让单实例锁 | 同左 | 同左 |

- **Q2 轮询与自动下载**：**首轮默认全关**——`poll_interval = 0`（不轮询）、`auto_download = false`。
  `UpdaterService` 的能力与开关都在，但首版不把高副作用行为默认打开；真机跑通后若要翻默认，**必另笔且晚于实账**，
  沿用本仓「发布链开关默认走旧行为」的同一纪律。
- **Q3 清单谱系**：**开新谱系，不复用 v1 身份**。payload 版本字段写 `schema: 2`，但 profile 认领按
  `schema + product + format` 三元组，新模块只认领 `format: "fns-v2"`；v1 清单在新模块下**明确拒绝**（`UnsupportedSchema`），
  绝不静默按 v2 语义解释。**配套硬要求**：防重放游标按 `format` 分键存储（否则 v1 与 v2 的 `release_seq` 会互相污染，
  把「见过 v1 seq=5」当成「见过 v2 seq=5」）。
- **Q4 旧档测试档位**：`fns_updater_back` 的 12 项只在 **windows `build-pack` 一档**跑（`ci.yml:41-43` 同一步追加
  `-DFENESTRA_ENABLE_UPDATER_BACK=ON`），不进 unix／macos 全矩阵；另设**每周 nightly ＋ dispatch-only 全跑入口**
  （沿用本仓 `fuzz-nightly.yml`／`soak-nightly.yml` 的体例），保证备用回归不只在 PR 前一瞬间被证明活着。

### 11.2 补充裁决（覆写 §7 表首行）

- **A · 不兼容＝删代码，不是留后门**：删除 `scripts/check_deprecated_apply.py` 与 `ci.yml:340-342` 的
  「Check deprecated updater apply usage」步骤——新模块根本没有单参重载，这道门对新模块是空断言；
  旧档 `updater-back/` 内的重载与其豁免测试原样冻结保留，**不**在新模块复刻任何 v1 兼容面。
- **B · 续传失败必须回退全量重下**，且任何路径都不得把半截件当完整包。四类触发（同一 attempt 预算内降级，不额外加次数）：
  ① 服务端忽略 `Range` 回 200 → 截断 partial 从头写；② `Content-Range` echo 的 start ≠ 磁盘偏移或 total ≠ 清单 `size`
  （`size==0` 时只校 start）→ 删 partial 全量重下；③ `416` 且磁盘长度 ≠ 清单 `size` → 删 partial 重下；
  ④ 任何**校验类**失败（`SizeMismatch`／`HashMismatch`）→ 删 partial（坏前缀永久续不上＝静默死循环）。
  只有**传输类**失败与取消保留 partial。
- **C · 信任根三条进验收，不靠文档声明**：
  ①「先验签后解析」——WP-3 用例：篡改 payload 任一字节 ⇒ 断言 profile `parse()` 调用计数为 0 且错误为 `SignatureInvalid`，
  变异锚＝把验签挪到解析之后必须红；②「`release_seq` 回滚保护」——WP-3 用例：同 seq 异版本 ⇒ `ReplayDetected`、
  游标回退 ⇒ `DowngradeRejected`/`ReplayDetected`（按实现取一），变异锚＝游标只大不回；
  ③「`KeyPurpose`+`key_id` 隔离」——WP-4/WP-5 各一条：用 Appcast 公钥签的清单必须验不过，`key_id` 缺失时按 v1 兼容取唯一
  Manifest 键、多键时必须 `KeyAmbiguous`。三条都要留**反向锚**（用例故意配错密钥必须红），不接受永绿断言。
- **D · commit 切分**：WP-0 与 WP-1 各一个独立 commit、各自单独推；WP-0 收口判据＝改前／改后 `ctest -N` **用例名逐条同集**
  ＋全量 ctest 同绿（基线留档 `/tmp/wp0-base-list.txt`、`/tmp/wp0-base-ctest.log`），更新器零行为变化。
- **E · 下游缓冲窗**：WP-1 落地后到 WP-8 之间，`FENESTRA_ENABLE_UPDATER`（新）与 `FENESTRA_ENABLE_UPDATER_BACK`（旧）
  **必须能同时 ON 且各自编译通过**（命名空间 `fns::updater` vs `fns::updater_back`、ctest 名带 `_back` 后缀即已隔离），
  让 mdpad／mote 有一个明确回退姿势：改链 `fns_updater_back` 即回到 v1 行为。WP-8 动手前先产出两家的**调用点→新 API 映射表**
  （mote 比 mdpad 深：`download_async`／`AsyncDownload`／`Keyring`／`make_system_http_client`／`NsisOptions`），
  逐项确认新 API 有对应物才动下游。
- **F · 受影响面勘正入文档**：WP-7 在能力矩阵与 `README.zh-cn.md` 里写明 **xiaotu-inventory 不链接 fenestra 更新器**
  （实测 include 与 target 引用均 0 命中），受影响面只有 mdpad 与 mote，避免后人按旧盘点误判。

## 12. 落地轮（dated 2026-12-07 · WP-0／WP-1／WP-2）

> 本节只记已实测的结果；§8 表与 §11 裁决原件不改写。引用行号均为落笔时的工作树实测值。

- **WP-0＝`654efc2`，WP-1＝`4809c8e`，WP-2＝`edfb9f6`**（各自独立成笔，符合 §11.2 D）。三笔均在本地，
  **未推**——推送与发布/tag 一样等明示词。
- **WP-0 的「行为中性」证据**（三条独立，不接受「看起来没改」）：改前／改后 `ctest -N` 用例名集合 `diff` 为空
  （98 条）；全量 ctest 98/98 绿；警告画像与基线逐条同为 38 条。另加一条这才是中立化的真目的：
  **更新器 OFF 的默认构建首次可独立通过**（`http_commands_test`／`leak_probe`／插件测试不再伸手进可选模块）。
- **WP-1 的两处与方案不同，按实况记**：
  ① `FENESTRA_ENABLE_SIGN` 独立门**附带硬前置**——`tools/sign` 仍复用 v1 的 `base64_encode`／`base64_decode`／
  `parse_envelope`，故门内 `if(NOT TARGET fns_updater_back) message(FATAL_ERROR …)`。解耦留到 WP-6 切 v2 语义时做，
  §10「先给独立门」这条不因此失效：门已独立，依赖是显式报错而非隐式夹带。
  ② `release.yml` 四处 configure 保留 BACK＋SIGN，没有按字面只开新门——`cli_release_exec` 是 publish 前的既定闸门，
  静默从发布 ctest 里消失比多编一个旧档更糟。
- **WP-2 收口判据逐条对账**：默认 OFF（默认构建 86 条用例、`libfns_updater*.a` 均不存在、新名 0 泄漏）；
  开门即编译（与 BACK＋SIGN 三门同开全树通过）；每件 TU ≤500 行（`check_line_limit.py` OK，新件最大 162 行）；
  错误码表与文案有对应用例（`error`／`version`／`channel`／`updater_options`／`http_iface`）。
  两侧同开注册面＝103 条全绿，其中旧档 11 条带 `_back`。
- **裁决 E 已实证**：新旧命名空间／target／ctest 名三套互不重名，同开同测通过；唯一撞名是 `config`
  （kernel 侧既有）→ 配置默认档用例改名 `updater_options`，属命名避让，非语义冲突。
- **五把变异锚闭环**（刀落上→点名用例先红→字节级还原→重编回绿）：
  M1 `to_string` 两条文案塌陷（SizeMismatch 写成 hash mismatch）→ `error` 红；
  M2 渠道改成只按 published 判定 → `channel` 红；
  M3 版本段数判式 `!= 3` 改成 `> 3`（两段被接受）→ `version` 红；
  M4 删掉 `get_stream` 进入前的取消检查 → `http_iface` 红（反向锚＝`get_calls` 必须为 0）；
  M5 把 `poll_interval` 默认翻成 24h（违 Q2）→ `updater_options` 红。
  M2 第一把刀曾写成 `return true`，被 `-Wunused-parameter` 挡在编译期＝无效变异，已换成可编译形态重跑。
- **两条手法记档**（后续 WP 会反复用到）：
  ① 块视图 `std::span<const std::byte>` 只在 sink 回调期间有效——响应体随 `get_stream` 返回析构，
  测试必须在回调内拷出字节；留 span＝悬垂读（首轮 `http_iface` 正是这样「绿得可疑」）。
  ② 变异还原后必须 `touch` 源并确认 `.o` 严格更新：同秒 mtime 会让 make 判定无需重编，
  表现是「源码 sha 已回到基线、用例仍红」的假红（本轮 M3／M5 各撞一次）。

## 13. 落地轮（dated 2026-12-07 · WP-3 信任根）

- **范围**：v2 自有 JSON／base64 严格解码＋外层信封、`Keyring`（`KeyPurpose`+`key_id`）、发布游标存储
  （`judge_release` 纯判定＋内存／文件两实现）、`AutoUpdater::check_for_updates` 的顺序纪律。
  新件＝`updater/src/{json,base64,manifest,keyring,state,updater}.*` ＋ `include/fns/updater/{manifest,keyring,state,updater}.h`
  ＋四本用例 `updater/tests/{manifest,keyring,release_state,trust}_test.cpp`。
- **四面账（本机实测）**：三门同开全量 ctest **107/107**（较 WP-2 ＝＋4 本，构建日志 0 warning）；
  默认 OFF 86/86 且不产出 `libfns_updater*`；`check_line_limit.py` OK（新件最大 `json.cpp` 490 行，已贴近顶格）；
  旧档 11 条 `_back` 未受影响。
- **ctest 命名避让第二处**：`state`／`state_test` 已被 kernel 侧占用（`CMakeLists.txt:1037-1040`），
  v2 游标用例据此更名 `release_state`／`release_state_test`。其余 `manifest`／`keyring`／`trust` 无撞名。
- **裁决 C 三面落点**（不是文档声明，是跑出来的用例）：

  | 条 | 用例 | 断言 |
  | --- | --- | --- |
  | ① 先验签后解析 | `trust` ①／①b／①c | 篡改 payload ＋ 用另一把合法密钥签 ⇒ `SignatureInvalid`，且 profile 的 `supports`/`parse` 计数**均为 0**；①c 用合法清单证明计数 1（否则「0」是空断言） |
  | ② `release_seq` 回滚保护 | `trust` ②／②b／②c／②d ＋ `release_state` 判重全表 | 序号回退 ⇒ `ReplayDetected` 且游标保前值；同序号同版本 ⇒ 幂等放行；同序号异版本 ⇒ `ReplayDetected`；游标 `commit` 自身拒绝回退（store 层第二道门） |
  | ③ 用途隔离 | `keyring` 2／3 ＋ `trust` ⑥⑦ | Appcast 钥不得签清单：`select(Manifest,"<appcast id>")` ⇒ `KeyNotFound`；缺 `key_id` 时唯一则取、多把 ⇒ `KeyAmbiguous`、零把 ⇒ `KeyNotFound` |
  | Q3 谱系隔离 | `release_state` 用例 2 | `fns-v1` 游标 seq=9 不压制 `fns-v2` seq，反之亦然（键＝product＋format＋channel） |

- **一处按「删代码」覆写裁决 C 的字面**：③ 原文写「`key_id` 缺失时按 v1 兼容取唯一 Manifest 键」——「唯一则取」保留，
  但 v1 那条**「keyring 为空就回退裸 `public_key_hex`」的兜底在新模块不存在**（§11.2 A）。
  后果是一条明确行为差：配置漏登记密钥时 v2 首次检查即 `KeyNotFound`，而非拿调用方另传的公钥凑合验（`trust` ⑥ 钉住）。
- **`AlreadySeen` 语义定档**（首轮用例曾把它与「无更新」混为一谈，属测设错，不是实现错）：
  同序号同版本＝**幂等放行、照常返回 `UpdateInfo`**，否则一次下载失败后再也拿不到同一版本；
  「已是当前版本」才返回 `nullopt`。写进 `state.h` 注释与 `trust` ②b／②d 两条用例。
- **首轮实测缺陷（v2 自有件，不外溢 v1）**：`base64_decode` 的尾组残留位只校了低 6 位，
  两字符组里 `b` 的低 4 位残留被放过——`"YR=="` 曾被解成 `0x61` 而非拒绝。判据＝`manifest` 用例该行先红，
  修＝掩码改 `0xFFFF`（位序 a=23..18／b=17..12／c=11..6／d=5..0）。非安全洞（比对用解码后的原始字节），
  但违「严格解码」契约，留档以免后人在此处放松。
- **五把变异锚闭环**（刀落上→点名用例先红→sha 级还原→重编回绿）：
  M1 验签失败改成继续（`return SignatureInvalid` → `verified = true`）→ `trust` ① 红（`<value>`＋profile 计数非 0）；
  M2 渠道判定的两个实参互换 → `trust` ④ 红（beta 漏进 stable，且 `cursor_key("beta")` 被污染）；
  M3 同序号异版本并入幂等分支 → `release_state` 判重表＋`trust` ②c 双红；
  M4 内存游标的回退拒绝改成恒假 → `release_state` 红；
  M5 选钥忽略 `purpose` → `keyring` 红（三条：跨用途命中、`crossed` 不再报错）。
- **手法补记（覆写 §12 的 ②）**：同秒 mtime 不只造成「还原后仍红」的假红，也造成「刀没落上」的**假锚**
  （本轮 M2 第二轮就报了「变异未致红」，实为 mutated 构建被 make 跳过）。故 `bump()`（等待→`utime`→再等待）
  在**每把刀落刀后与还原后各做一次**，不能只做还原侧。
- **残项（交 WP-4）**：feed 取回（`HttpFeedSource`）、`sha512`（v2 自有件，当前清单只在解析期校形态）、
  流式下载与断点续传（裁决 B 四类回退触发）、`Content-Range` 解析进 fuzz 面。

## 14. 落地轮（dated 2026-12-07 · WP-4 下载层）

- **码笔＝`90aebe0`，格式笔＝`b0886a9`**（均在本地，**未推**：推送／tag 一样等明示词）。
- **范围**：`crypto/{include/fns/crypto/sha512.h,src/sha512.cpp}`（流式 SHA-512，FIPS 180-5）、
  `include/fns/kernel/http_range.h`＋`src/http/http_range.cpp`（`parse_content_range`／`find_header`／
  `accepts_byte_ranges`，放 ungated 的 `fns_http` 以便 kernel 侧直测）、`updater/{feed,download}.{h,cpp}`、
  kernel 流式接口新增 `on_head` 头回调＋2xx 交付门（curl／winhttp／apple／none 四平台同形），
  `http_iface_test` 据此同步。新用例 5 本：`sha512`／`http_range`／`download`／`download_verify`／`feed`。
- **五面账（本机实测）**：开门全量 ctest **112/112**（较 §13 的 107 ＝＋5 本，构建 0 编译告警——
  日志内 38 条全是既有的 `ld: warning: ignoring duplicate libraries`，与更新器门无关，已按 `link.txt` 属主分责）；
  默认 OFF **88/88**（86→88 的两本＝`sha512`／`http_range` 不进门，按 §3「共用件先中立化」设计如此）＋ 0 个 `libfns_updater*`；
  `check_line_limit.py` OK（新件最大 `download.cpp` 325／`download_test.cpp` 329）；
  `format.sh --check` rc=0；`fuzz_seed_replay` **32 条**（25→32＝`range_*` 七枚种）。
- **裁决 B 四类回退落点**（每类既有用例也有变异锚，不只写注释；引用均为落笔时盘上行号）：

  | 触发 | 实现位点 | 用例（`updater/tests/download_test.cpp`） | 期望的可观测量 |
  | --- | --- | --- | --- |
  | ① 服务端忽略 Range 回 200 | `download.cpp:208` 带内截断＋摘要清空 | `:97` 块 | 就地转全量：`requests.size()==1`（`:109`），不回开盘重发 |
  | ② `206` 回显起点≠盘上偏移 | `download.cpp:233` | `:118` 块 | 本段作废＝该轮 **`delivered==0`**（`:144`）＋第二轮开盘即空 |
  | ② `206` 回显 total≠清单长度 | `download.cpp:233` 同支 | `:148` 块（含 `:173` 无 `Content-Range` 的无从判定支） | 同上：服务端给的不是这个包 |
  | ③ `416` 且盘上长度≠清单长度 | `download.cpp:277` | `:189` 块 | 删不可信前缀后全量重下（`:209` 第二轮 `range` 缺省）＋错误页 body 不入包 |
  | ④ 校验类失败（Size／Hash） | `download.cpp:293`／`:304` | `:217`／`:243` 块 | `prefix_at_retry==0`——坏前缀不带进新档 |

- **`kMaxAttempts=2` 封顶有硬断言**：`download_verify_test.cpp:98` 钉「一轮续传＋一轮全量，封顶两次」，
  防后续把重试改成无界（无界重试在持久 5xx 下会挂住前台检查）。
- **七把变异锚闭环**（刀落上→点名用例先红→`cmp` 字节级还原→真重链→回绿；红点行号即点名断言）：
  A `buffered_ <= 112` → `<` ⇒ `sha512` 红（`pattern-len-111`，钉填充边界）；
  B `status == 200` → `201` ⇒ `download_test.cpp:109`（忽略 Range 的识别）；
  C `parsed->start != resume_from` → `>` ⇒ `:144`（回显不符必须作废本段）；
  D `head_status == 416` → `415` ⇒ `:208/:209/:213/:214`；
  E HashMismatch 分支 `use_range || truncated_to_full` → `&&` ⇒ `:235/:236/:239/:240`；
  F 进度压制条件改成恒真 ⇒ `:55/:56/:94/:114/:214`（事件数与终态各算各的）；
  G `feed_prefix(partial, resume_from, …)` 的偏移改成 `0` ⇒ `:88/:89/:91`（钉「流式哈希覆盖盘上前缀」，
  否则续传成品正确但摘要只算了后半段）。
- **测设四处按实况纠正**（首轮红都是我的期望错，不是实现错，逐条回源码重推后改判据）：
  ① `bytes 0-4/5` 是**合法尾段**（闭区间末位＝`total-1`），越界判据是 `end>=total`；
  ② 「坏前缀后盘上无残留」不能看 `partial_count`——下载层在发请求**之前**就已 trunc 开档，钩子时刻恒为 1，
  改成 `partial_bytes==0`（第二轮开盘即空）；
  ③ `size==0` 清单的进度事件数是 5 不是 4：无 `declared` 就无压制，末块照常上报，校验通过后再发一次完成信号；
  ④ 非法 digest 的 partial 名里 `<` 与 `>` **都**映射成 `_`（`a b_u_x_y.invalid.partial`），用独立小程序实测取真值。
- **一处为让锚可落而改的测桩设计**：Fake 原先累计「交付给 sink 的字节」，于是 C 刀（回显不符仍收下）
  最终成品仍正确——尺寸／哈希网在末尾替它兜住，断言变成空断言。改成只累计**被接收方收下**的字节
  （sink 返 false 即不计），C 刀才在 `:144` 精确显形。教训＝**净在下游，观测必须挪到刀所在的那一层**。
- **格式判定版本坑（覆写本轮先前结论）**：本机裸 `clang-format` 是 23.1.6，与 CI 固定的 21.1.8 判定不同；
  先前「我的文件干净」是按 23.1.6 读的，换 `format.sh`（优先取 `.venv-fmt/bin/clang-format`）重跑才显出
  `http_range.h` 注释折行与 `plugin_signature.cpp:103-104`（后者系 WP-0 把 `fns::updater::` 改写成
  `fns::crypto::` 少一列所致，随 `b0886a9` 修）。判据一律走 `scripts/format.sh`，且 `--check` 的 rc 要显式取：
  `format.sh --check | tail` 会把 rc=1 吞成 0。
- **残项（交 WP-5）**：事件流（`events.h`）、`UpdaterService` 轮询／退避／单飞（Q2 默认全关）、
  `quit_and_install` 与 `ApplyStrategy` 四实现＋`relaunch`、安装策略三档，
  以及裁决 C 要求的 WP-5 侧信任根用例（事件序断言里也要有「验签先于解析」的计数反向锚）。

## 15. 裁决 A 落地（dated 2026-12-07 · 删旧静态门，不留后门）

- **本笔＝删代码而非放宽作用域**：`scripts/check_deprecated_apply.py` 整体删除，`ci.yml` 的
  「Check deprecated updater apply usage」步骤一并摘除（quality 作业 11 步 → **10 步**，`ruby -ryaml` 复解析通过）。
  勘正 §11.2 A 的行号：该步实际在 `ci.yml:344-346`，非 §11.2 记的 `340-342`（后者系方案落笔时的快照）。
- **删前证据**：脚本自身 rc=0（双仓无在案违例），删掉的不是「还拦着东西」的门；对新模块更是空断言——
  v2 里根本没有单参 `apply_update`／`relaunch`，正则永不命中。
- **结构防线仍在，且不依赖被删脚本**：`updater-back/include/fns/updater_back/apply.h:77`（`apply_update`）与
  `:90`（`relaunch`）的 `[[deprecated]]` 原样冻结，配 `fns_apply_warnings` 的 `-Wall -Wextra -Werror`
  ⇒ 任何新调用在编译期即红；唯一豁免＝`updater-back/tests/apply_test.cpp:23-27` 的 diagnostic pragma（该文件本就以覆盖旧重载为目的）。
  即「静态扫描是第二道兜底，第一道是编译器」——§11.2 A 的删门判断以第一道仍在为前提。
- **指针清扫（六处活文档）**：`code-wiki/{11-testing-quality,08-updater,12-ci-release}.md` 与英文同三份
  （表格行删除／闸门描述改指编译期防线）＋`docs/api.md:573`、`docs/en/api.md:1376` 的括注＋
  `updater-back/tests/apply_test.cpp:22` 的注释。**归档件不改写**：`docs/external-events.md` 四条 dated 日志、
  `docs/capability-matrix.md:203` 的实测补记、本方案 §2 盘点与 §7 表——只在 `docs/updater-electron-direction.md:69`
  追加 dated 说明（那段的「静态检查判据形态」思路仍成立，落地时按新模块重设作用域）。
- **后置判据**：`.github/` 内 0 命中；`format.sh --check` rc=0（CI 同版 21.1.8）；`check_line_limit.py` OK；
  `check_docs_i18n_parity.py` OK；两棵树重编 0 编译告警、ctest **112/112** 与默认 OFF **88/88**。

## 16. 落地轮（dated 2026-12-07 · WP-5 落地与调度）

- **交付面**：`updater/{include/fns/updater,src}/{apply,apply_detail,apply_verify,apply_win,pe_probe,events,install,service}`
  ＋测试七 TU（`pe_probe`／`nsis_verify`／`apply`／`events`／`install`／`service`／`service_policy`），全部在
  `FENESTRA_ENABLE_UPDATER` ＋ `FENESTRA_BUILD_TESTS` 门内注册（默认 OFF 的树用例数不变）。
  收暂存面时按本会话记忆列清单，漏了 `src/pe_probe.cpp`（声明在 `apply_detail.h`、实现单独成文，故容易被漏）：
  该文件未入库时工作树仍全绿，只有从提交树重配才暴露 ON 树引用缺失源。**判据改为提交前 `git status --short`
  的 `??` 必须为空**，而非依赖自记的文件清单。
- **对 §5 表的一处偏差（有意）**：`quit_and_install`／`install_pending_at_startup` 挂在 **`UpdaterService`**
  而非 `AutoUpdater`。理由＝这两个动作要发 `Applying`／`Applied` 事件，而事件总线属于服务层；
  `AutoUpdater` 保持「取清单＋取包」的无策略纯函数面，宿主可以只用它而不引入调度线程。
- **v2 相对 v1 的两处实质改进**（不是改名）：
  ① macOS 解包由 `std::system("/usr/bin/ditto …" ＋ shell 引号)` 改成 **`posix_spawnp` 参数数组**，
  包路径里的 `'`／`$`／反引号／空格不参与解析——用例直接用一枚名为 `we ird '$\`x.app.zip` 的真 zip 钉住；
  ② PE 判定补 `e_lfanew` 的**越界与回绕守卫**（`e_lfanew > size`、`e_lfanew + 6 > size`），
  v1 靠 `seekg` 失败被动兜住，`0xFFFFFFFF` 这类内容会把流搞坏后按「读不到」蒙混。
- **裁决 C 的 WP-5 侧信任根案**＝`install_test` 的「成品摘要复核先于 apply」：标记合法但落盘包被改动
  ⇒ `HashMismatch`，且 `apply_calls == 0` 作计数反向锚（顺序写回「先装后验」即显形），连包带标记一起摘掉。
- **本笔抓到的一个真缺陷（产品码，非测设）**：`UpdaterService::tick()` 在持 `mu_` 的落账段末尾调
  `emit_error()`，而 `emit_error` 自己要取 `mu_` ⇒ 首轮失败即自死锁。`sample` 栈实证
  （`main → tick (service.cpp:164) → emit_error (service.cpp:75) → __psynch_mutexwait`，
  快照 `/tmp/wp5-deadlock-sample.txt`）；修＝落账段收进内层作用域，事件一律发在锁外。
  还原该修法（把 emit 挪回锁内）后用例挂死 8s 无输出＝A9 锚，不是靠推理判的。
- **测设自纠（四处，全部记原判断为何错）**：
  ① 我最初把 M-E 写成「`1.4.2` 对 `1.4.2.0`／` 1.4.2 ` 应通过」，与 `Version` 的**恰好三段、纯数字、不 trim**
  契约冲突（`updater/include/fns/updater/version.h:12`），且 `apply_verify.cpp` 的注释举了同一个错例——
  两处一起改：用例改钉 `01.4.2`/`1.4.02` 通过、`1.4.2.0`/带空白/带前缀判红，注释写明「宽容度以
  `parse_version` 的语法为界，归一是调用方 `version_probe` 的职责」；
  ② `fs::permissions(p, exec_bits, ec)` 第三参默认 `change_perms`＝**替换**全部位，脚本变成 `--x--x--x`
  后 `execv` 报 EACCES ⇒ relaunch 子进程 127；要 `perm_options::add`；
  ③ `CHECK(log == std::vector<std::string>{"a", "b"})`＝函数式宏里的花括号逗号被当参数分隔，
  一律先具名再断言；桩 lambda 两支返回类型不同（`unexpected`／`expected`）必须显式写返回类型；
  ④ `install_test` 的「形态」节**故意**在 `dl` 留坏标记（读侧不自动清理是要钉的行为），
  下一节因此假红——补装节从清空目录开始并注明原因，而不是把上节改成「读完就删」。
- **变异锚九把（逐把落刀→grep 回读新串→构建→红因命中点名断言→还原→`cmp` 逐字节同→重编回绿）**：
  A1 停用 M-C／A2 M-E 退化成字符串等值／A3 `pre_apply` 挪到 apply 之后／A4 停用待装摘要复核／
  A5 PE 白名单放进 Itanium／A6 `unsubscribe` 不再幂等／A7 停用 DeferredAtStartup 默认档／
  A8 停用单飞／A9 emit 挪回锁内（挂死型）。九把全闭环。
  **判例＝还原侧也要 settle**：第一轮 A2/A5/A8 报「还原后仍红」，源码已逐字节还原而 `.o` 未被判过期
  ＝stale 二进制假红；两侧都 `sleep 1.2 + touch` 重跑才九把齐。
- **后置判据**：ON 树 ctest **119/119**（112→119＝本笔七例）、默认 OFF 树 **88/88**、两棵树 0 编译告警；
  `check_line_limit.py` OK（`service_test` 原 503 行按结构拆成两 TU＋共用 `service_test_support.h`，未加豁免）；
  `format.sh --check` rc=0（CI 同版 21.1.8）；`fuzz_seed_replay` 32 seed 全 OK（本层入口是路径与
  已验签清单，不新增 wire 面种子）。
- **残项（交 WP-6）**：`gen_release_manifest.py` 出 v2、`fns-sign` 新语义（`key_id`＋`--from-latest-yml`）
  与解耦 v1 base64／信封、v1 清单以 `UnsupportedSchema` 拒绝的发布链演练。

## 17. 落地轮（dated 2026-12-07 · WP-6 发布链切 v2）

- **交付面**：`scripts/gen_release_manifest.py`（只出 schema 2；**单份** `manifest-feed.payload.json`
  ＋ `manifest-feed.json`；新增 `--product`／`--key-id`／`--from-latest-yml`；`files[]` 按「同平台可安装形态
  在前」定序＝客户端 `select_artifact` 取首个匹配项的顺序契约）；`tools/sign/src/main.cpp`（改链 v2 的
  `base64`／`decode_envelope`／`parse_manifest_identity`，新增身份闸门与 `--key-id` 收发，v1 分支删除）；
  `CMakeLists.txt`（`FENESTRA_ENABLE_SIGN` 的硬依赖从 `fns_updater_back` 换成 `fns_updater`；
  新用例 `release_chain_v2` ＝ `scripts/test_release_chain_v2.cmake` × `updater/tests/release_chain_v2_probe.cpp`）；
  CI／preset 六处门位（`ci.yml` unix 与 windows build-pack、`release.yml` 三平台 build-rel 与 publish 侧
  `build-sign`、`updater-back-nightly.yml`、`CMakePresets.json`）＋ `release.yml` 正文改指 `manifest-feed.json`。
- **矩阵口径落定**：v2（含 `fns-sign` 与契约探针）进 unix／macos 常规矩阵；windows `build-pack` **双开**
  同树跑（顺带证裁决 E 的缓冲窗＝两 target 可编可测）；`updater-back-nightly` 改为**只开 BACK**，
  实证「回退姿势＝单门可用」——该树 `cli_release_exec` 注册数 0（无 `fns-sign`）＝反向锚，
  备用档若隐式依赖 v2 或签名工具就会在此显形。
- **本机四态势账**（macOS／AppleClang 17／Release，每态势**全新 binaryDir**）：v2 单开 **109/109**、
  BACK 单开 **99**（唯一红 `cocoa_window_lifetime`＝窗口域已知档，默认 OFF 树同一例绿⇒时序相关，非模块引入）、
  双开 **120/120**、默认 OFF **88/88**；四棵树编译告警数相同（37 条全是既有 `ld: ignoring duplicate
  libraries: 'libfns_kernel.a'`，diff 空＝v2 面 0 新警告）；`fuzz_seed_replay` OK；
  ASan（Debug＋`-fsanitize=address`）更新域 **19/19**；`check_line_limit.py`／`format.sh --check`（21.1.8）／
  `check_docs_i18n_parity.py` 全 rc=0。
- **判例一（本轮最重）＝「全绿」账要在全新树复现，子集绿不是全量绿**：`nsis_verify` 在全新 v2 树
  **SEGFAULT**，而 §16 那本记的是「ON 树 119/119」——两个错叠加：① 那台 `build-wp6` 里
  `pe_probe_test`／`nsis_verify_test` **二进制根本没产出**，我却只跑过 `-R "cli_release|release_chain_v2"`
  子集（`ctest -N` 的 Total Tests 与日志内该用例名行才是「跑到了」的证据）；② 真因是测试桩
  `options.runner = Runner{}.hook()`——lambda 捕获临时量 `this`，`options.runner` 活到 `apply_update` 内部
  ⇒ **stack-use-after-scope**（ASan 报 `nsis_verify_test.cpp:35` 读越界，栈帧落在 `main` 的临时对象上）。
  旧二进制没显形＝UB 恰好没踩到，属假绿。修＝五处桩全部改**具名** `Runner`，并补
  `CHECK(runner.calls == 1)` 把「失败判在装后复核层，不是没跑安装器」钉成点名断言。
  **判据新增**：持有捕获型 `std::function` 的桩用例须过一遍 ASan；引用 N/N 前先核 `ctest -N` 计数。
- **判例二＝OUT 目录名与目标文件同名会被自己毁掉**：`release_chain_v2` 首次运行报
  `exit permission denied`——早前一次失败运行把 `file(REMOVE_RECURSE ${OUT})` 的 `OUT`（当时等于探针
  可执行文件路径）重建成**目录**，占住了 exe 位置。改名为 `release-chain-v2-work` 并清残件后正常。
- **判例三＝`if(DP_TOKEN STREQUAL "")` 不是「未传即默认」**：CMake 在变量未定义时比较的是**字面名**，
  `dep_probe` 的 `TOKEN` 默认值永不生效；写作 `if("${DP_TOKEN}" STREQUAL "")`。该缺陷的表现是
  `[dep:sign-mac]` 这类旧入口判据被新措辞误红，而不是断言静默通过。
- **变异锚四把（逐把：落刀 grep 回读新串＝1／原串＝0 → 构建 0 新警告 → ctest 红 → 红因命中点名断言
  → 还原＋`touch` → 回绿）**：
  | 锚 | 刀口 | 点名红因 |
  | --- | --- | --- |
  | M-1 | `tools/sign` 身份闸门旁路（`&& identity.schema == 99`） | `[反向锚] fns-sign 仍肯签 schema 1 清单`（并触发「拒签仍落信封」） |
  | M-2 | `files_from_latest` 盘上摘要复核短路 | `[反向锚] 摘要不符仍退出 0＝latest.yml 被无条件采信` |
  | M-3 | `files_from_assets` 排序改「压缩包优先」 | 探针 `picked->url.ends_with(".exe")` |
  | M-4 | `verify` 只在信封无标签时判 `key_id` | `[反向锚] key_id 不符仍验签通过（多钥轮换形同空转）` |
  M-1 的刀口要「两个条件一起失效」才显形：夹具是 schema 1 **且** 无 `format`，任一单独闸门都能拦住＝
  削一边仍绿属预期重叠覆盖，非假锚。
- **契约边界（本笔裁定，WP-7 落文档）**：发布链默认**不写** `product`＝通用 feed。`V2Profile::supports()`
  在 profile 侧带产品名时要求清单同值，故「客户端按产品收窄 ＋ 清单不带 product」＝`UnsupportedSchema`。
  要按产品隔离 feed 时发布链显式 `--product`，不做静默兜底。
- **残项**：① v2 的 **CI 账未收**（未获推送授权，本机四态势不代称远端绿）；② `release.yml` 的
  dispatch／tag 签名链演练未跑＝等发布词；③ 资产名从 `manifest-<platform>.json` 改为
  `manifest-feed.json`＝下游若按旧名取资产需同步（进 WP-8 调用点表）；④ `README.zh-cn.md:390`、
  `docs/catchup-release-chain.md:16`、`code-wiki/{,en/}12-ci-release.md` 仍写旧形态（WP-7 中英对偶一并改）。
  已随手勘正＝`fns release status` 的资产配对注释按「v2 单份 `manifest-feed`」重写（原写「逐平台」）。

## 18. 落地轮（dated 2026-12-07 · WP-7 文档面收口）

- **文档集（中英对偶同改，一笔 docs）**：`README.zh-cn.md`、`docs/api.md`＋`docs/en/api.md`、
  `docs/capability-matrix.md`＋`docs/en/capability-matrix.md`、`docs/migration.md`、
  `docs/updater-win-apply.md`、`docs/catchup-release-chain.md`（§1 那条「不改清单格式」按 dated 追加覆写）、
  `docs/external-events.md`（§7.3 静态门那条按 dated 追记裁决 A 后的作废修法）、
  `code-wiki/{README,01,02,04,05,06,07,08,10,11,12}.md` 与 `code-wiki/en/` 同名件（`03`/`09` 无更新器面，未动）。
- **本笔勘正的失实／归属错（逐条回源核过，非措辞调整）**：
  1. **NSIS 注册表契约不存在**：旧文档把 HKCU 卸载键与 `InstallDirRegKey` 写成更新器取安装位置的真源。
     实况＝v2 NSIS 策略的一切入参由调用方显式给出（`NsisOptions`，`updater/include/fns/updater/apply.h:41-59`），
     装后校验默认读安装 exe 的 `VS_VERSION_INFO` FileVersion；那些键只是**安装器自己**找回上次目录用
     （`packaging/fenestra.nsi:23-26/39-43`）。
  2. **`ReleaseStateStore::commit_seq` 是 v1 归档方法名**：v2 为 `commit(key, cursor)`（`state.h:49-61`，
     键＝`CursorKey{product, format, channel}` :29-30），`commit_seq` 只在
     `updater-back/include/fns/updater_back/state.h:53`。此串同时活在**产品诊断文案**里＝码笔单列
     `70f506a`（`error.h` 的 `CursorVersionMissing` 文案），文档面随之同步；`error_test.cpp:59` 只断言非空，
     故无需改用例＝该文案没有字面判据（属已知测设缺口，不在本笔补）。
  3. **`notes` 别名不存在**：解析只读 `releaseNotes`（`updater/src/manifest.cpp:76`）落 `UpdateInfo::notes`，
     生成端也只写 `releaseNotes`（`scripts/gen_release_manifest.py:308`）——旧写法「兼容 `notes`、`notes` 优先」为臆造。
  4. **超时归属分层**：重定向 20 跳上限属更新器（`updater/src/http_system.cpp:14`，:32 处生效）；
     连接／接收超时属底层 `fns_http` 未显式 `timeout_ms` 时的默认（`src/platform/http/http_winhttp.cpp:264-266`、
     `http_curl.cpp:195`、`http_apple.mm:225-230`）——更新器自身**从不设超时**。
  5. **AppImage 取件名**：策略靠 `APPIMAGE` 环境变量定位（`updater/src/apply.cpp:327-359`），未设置＝`ApplyUnsupported`；
     「按清单 version 派生 `Fenestra-<版本>-x86_64.AppImage`」＝臆写（该串全仓 0 命中）。
  6. **归档 ctest 数**：带 `_back` 的名＝**11 项（macOS／Linux）**＝10 单测 + `e2e_update_back`，Windows 另加
     `relaunch_win_back`＝12（锚 `CMakeLists.txt:251-373` 的 11 个 `add_test` ＋ :1689-1691）。
  7. **CI 覆盖面两处臆造**：`ci.yml` 触发面只有 push main + pull_request（`:6-9`，**无 dispatch**）⇒ 归档的
     「全跑入口」只可能是 `updater-back-nightly.yml`；且**不存在任何在 Windows 上生成 v2 清单的 CI 步骤**
     （清单生成只在 publish 任务：`release.yml:363/374/495`）。
- **锚表重算（v2 块 :374-539 插入令根 CMakeLists 整体后移，逐行回源而非局部补）**：
  `code-wiki/{,en/}10` 的 option 全表与 target 全表；`11` 的注册区 960-1805／跨平台单测 960-1540／
  CLI `1203-1259`（`cli_release_exec` 另需 `fns-sign`：:1244-1252）／Linux 1409-1437／Cocoa 1439-1470／
  Win32 1472-1508／`fns_add_e2e_test` 1647-1663／三平台注册区 1665-1745／仅 Windows 区 1748-1804／
  验收 1779-1790／泄漏 1793-1796 与 1800-1803；`01` 平台层 758-957；`05` cmdgen 69-83；`06` fns_cli 86-112；
  `07` plugin host 697-707；`02` 单实例三条 130/133/139（契约注释 135-138）。
- **工作流清单勘正**：`.github/workflows` 实有 **7** 个文件（`ci.yml` 365／`release.yml` 759／`docs.yml` 19／
  `fuzz-nightly.yml` 101／`updater-back-nightly.yml` 82／`soak-nightly.yml` 171／`gitee-notes-sync.yml` 118 行），
  旧写「四个 workflow」随之改；页 12 §5 补齐归档夜间件（cron `23 4 * * *` `:9-10`、dispatch `build_config`
  `:11-16`、三平台矩阵 `:22-23`、**只开 BACK** `:43-50`、空跑守卫 `:74-82`）与另两件归属说明。
  另一处形态差异落档＝v1 有 `download_async`（`updater-back/include/fns/updater_back/updater.h:58`），
  **v2 只保留同步 `download_update`**（`updater/include/fns/updater/updater.h:42-44`，无异步/回调变体）。
  ⇒ dated 复核（2026-12-07 · WP-12 落地轮，本笔）：**这一格已补上**＝v2 现有 `async.h` 的
  `download_update_async`／`AsyncDownload` 薄封装异步面（见 §24）；上面那句只描述 WP-4 当时的形状，历史正文不改写。
- **fuzz 面补账**：`tests/fuzz/seeds/` 实测 **32** 个（`frame_*` 11／`b64_*` 8／`cmdgen_*` 6／`range_*` 7，
  旧写「25 个、b64 7」）；夹具＝`tests/fuzz/fuzz_harness.cpp` 四检查函数 :24-106（含 #12 新增
  `check_content_range` :83-106）＋`run_once` :110-132，且夹具刻意不链 `fns_http`（`CMakeLists.txt:153-154`）。
- **门账（本机，逐条实测）**：`check_line_limit.py` rc=0（`OK: all first-party sources <= 500 lines`）；
  `check_docs_i18n_parity.py` rc=0（`OK: 3 篇…`）；`format.sh --check` rc=0（`format: clang-format version 21.1.8`）；
  码笔后全量 `ctest --test-dir build-wp6`＝`100% tests passed out of 109`（本轮 `cocoa_window_lifetime` 亦绿，
  该用例历来间歇＝不作「门已收」依据）。
- **五态势条目数（全新 configure，macOS／`CMAKE_BUILD_TYPE=Release`，`ctest -N`）**：三门全关 **88**／
  仅 v2 **107**／v2+SIGN **109**／仅 BACK **99**／v2+BACK+SIGN **120**。差额可解释＝v2 单元 19（:379-539）
  ＋ `release_chain_v2` 1（:565-578，另需 `fns-sign`＋python3）＋ SIGN 顺带解锁 `cli_release_exec` 1
  （:1244-1252）；BACK 档 11 项（含 Windows-only `relaunch_win_back` 与 `e2e_update_back`）。
- **未验证面（新能力一律按「未验证」起账，本笔只动文档，不得读成任何一格转绿）**：v2 的 CI 账（未推＝远端未跑）、
  Windows 真机装链（NSIS 静默／绿色整树替换／relaunch）、macOS `.app` 交换与公证后签名保全、Linux AppImage
  原地替换、轮询与自动下载默认关的实际行为、`fns-sign` 新身份闸门的远端样本、五态势的远端等价。
- **残项**：① WP-8 调用点表（mdpad `commands.cpp:225/:231`、`manifest-<platform>.json`→`manifest-feed.json`
  资产名、跨仓跟踪 issue 只做指针、回退姿势＝开 `FENESTRA_ENABLE_UPDATER_BACK`）；
  ② `code-wiki/{,en/}02-kernel.md` 其余 `runtime.h` 锚仍有约 +5 行漂移（本车道只按实测修了单实例三条，
  余下留内核档收口，避免跨车道重写）；③ 推送／dispatch／发布仍等明示词；
  ④ 本机 scratch configure 目录 `build-cnt-*`／`build-wp*` 待清理轮逐项裁（`build*/` 已在 ignore）。

## 19. WP-8 下游盘点（dated 2026-12-07 · 只盘不动手，逐格现测）

- **口径**：本节＝「调用点 → v2 API」映射表＋breaking 面清单。跨仓改动一律在**各自仓里另笔**，本仓只留指针；
  跟踪 issue 的创建仍等明示词。下面每条 sha/行号均为 2026-12-07 对本机工作树与 `git grep HEAD` 的实读，
  **覆写 §18 残项①里那句「mdpad `commands.cpp:225/:231`」＝该两处行号不实**（实测见下）。
- **断点的真源形状**：v2 沿用 `fns/updater/*.h` 这条 include 路径，但类型与方法名换了半边——
  v1 的 `Updater`／`UpdateConfig`／`check_now`／`download_now`／`download_async`／`AsyncDownload` 六件在 v2
  **不存在**（v2＝`AutoUpdater`／`UpdaterOptions`／`check_for_updates`／`download_update`，
  `updater/include/fns/updater/updater.h:22-54`，且 v2 无异步变体）；而安装层三件
  ⇒ dated 复核（2026-12-07 · WP-12 落地轮，本笔）：v2 现**有**异步面＝`async.h` 的 `download_update_async`／
  `AsyncDownload`，但与 v1 **同名异形**（`AsyncDownload::task`＋`task.wait()` ↔ v2 句柄的 `get()`），上面那句只作历史账。
  `make_nsis_strategy`（`apply.h:64`）／`make_green_tree_strategy`（`apply.h:39`）／
  `apply_update(package, strategy)`（`apply.h:74`）与 `Keyring`／`KeyPurpose`／`UpdateError`
  **同名同形保留** ⇒ 下游动的是「取清单＋下载」半边，装链几乎不动。
- **mdpad**（pin＝同树 `add_subdirectory`：`FENESTRA_ROOT` 取 CMake/环境变量，缺失即 `FATAL_ERROR`，
  `CMakeLists.txt:11-21`；清单地址 `MDPAD_MANIFEST_URL` 默认
  `https://dl.xiaotu.online/mdpad/updates/stable/manifest.sig`，`:63-70`）：v1 调用点＝
  `src/commands.cpp:137`（`UpdateConfig`）／`:139`（`cfg.public_key_hex`）／`:195` 与 `:373`（`check_now`）／
  `:381`（`download_now` → `pkg.exe`）／`:383`（`download_now` → `pkg.zip`），加上 `:304-:390` 的
  `SaveFlushStrategy`（`pre_apply` 保存回执编排）与 `:349`（`relaunch_target`）。迁移三件＝
  ① `check_now`→`check_for_updates`、`download_now`→`download_update`；② `public_key_hex` 单钥→`Keyring`
  登记（v2 无空 keyring 回退）；③ 端点形态从 `.sig` 单产物换成单份 `manifest-feed.json`（`schema:2` ＋
  `format:"fns-v2"` ＋ base64 `sha512`）＋ `release_seq` 必填。
- **mote**（HEAD `a787bd3`；**勘正 §3.7 表内旧行**：`modules/update-fenestra/` 已**跟踪在 HEAD**，
  「HEAD 未接线／工作树未跟踪」那条已被现测覆写）：**breaking 面最大的一家**——
  `native/CMakeLists.txt:21` 明写更新链依赖 `fns_updater`，`:23-24` 在 `MOTE_FENESTRA_SHELL` 下
  **`FORCE` 开 `FENESTRA_ENABLE_UPDATER=ON`** ⇒ 它取到 WP-1 之后的树就会直接编在 v2 头上。v1 符号落点＝
  `shell/mac/updater_fenestra_install.inc:103`（`fns::updater::Updater&`）／`:129`（`download_async`）／
  `:145`（`apply_update(package, *strategy)`）／`:188`（`UpdateConfig`）／`:190`（`make_unique<Updater>`）；
  `shell/win/updater_win_fenestra_flow.inc:172`（`UpdateConfig`）／`:174`（`make_unique<Updater>`）／
  `:176`（`AsyncDownload task = updater->download_async(...)`）；
  `shell/win/updater_win_fenestra_install.inc:18/50`（两种策略）／`:19/52`（`apply_update`）＝**v2 同名可用**。
  清单验签侧 `modules/update-fenestra/src/update_fenestra.cpp:52-80`（`Keyring`／`KeyPurpose::Manifest`／
  `keyring.verify`／`UpdateError`）全部活在 v2 面＝**这一半无需改**。
- **dev_card_cpp**（pin＝`cmake/FenestraVersion.cmake`：版本串 `0.2.1-beta.143+3458fef`、commit
  `3458fef1e56d52f70c0d43211f8431985817d517`、归档 `SHA256=8896dce5e818bf6cbbf37dc86720f0465ce5558f1ac9774582c283aaa6f0115f`；
  `shell/fenestra/CMakeLists.txt:5-16` 先 include 该件再走 `FetchContent` URL/URL_HASH，:6 **`FORCE` 开
  `FENESTRA_ENABLE_UPDATER=ON`**）：v1 面＝`shell/fenestra/update_service.cpp:57`（`UpdateConfig`）／
  `:64`（`make_shared<Updater>`）／`:79`（`updater_->check_now()`）／`:104`（`download_now`）＋
  `update_service.h:28/36`＋`commands_update.cpp:20`。
- **devcard2**（pin＝同结构 `cmake/FenestraVersion.cmake`：`0.3.0+4d82027`、commit
  `4d82027ad9fbac191368680c0216772367600607`、`SHA256=841aeb72d764b676c44759a993136893801fcac09aa041fb80015f93b7d3bae1`；
  `shell/fenestra/CMakeLists.txt:9-16`）：v1 面＝`shell/fenestra/update_service.cpp:41/59/118`
  （`fns::updater::Updater` 含注入 `HttpClient` 的构造）／`:45`（`check_now`）／`:54`（`download_async`）／
  `:110`（`UpdateConfig`）＋`update_helper.cpp:160`（`apply_update(package, *strategy)`＝v2 同名）＋
  `commands_update.cpp:35`。**这两家今天仍绿＝因为 pin 在 WP-1 之前的归档上**；breaking 只在抬 pin 时兑现。
- **xiaotu-inventory-2**：不链接本仓更新器，但自带一份 **v1 谱系**的清单生成件
  `tools/release/fenestra_manifest.py`（字段集 `schema/version/release_seq/url/sha256/size/notes/channel`，
  `:5` 与 `:45-49`；`:109-110` 硬断言 `schema == SCHEMA_V1`）⇒ 若要接 v2 谱系（base64 `sha512` ＋ `files[]`
  ＋ `format`）属该仓另笔，本仓不代改，也**不得**为了让它省事而把 v2 谱系放宽回去。
  `xiaotu-inventory`（一代）＝自研更新链，v2 破坏性变更对它无影响（§3.7 表已核）。
- **缓冲窗内对下游的唯一承诺（回退姿势）**：`FENESTRA_ENABLE_UPDATER=OFF` ＋
  `FENESTRA_ENABLE_UPDATER_BACK=ON` 即回到 v1 行为；但 include 路径要**同步**改回
  `fns/updater_back/*`（WP-1 之后 `fns/updater/*` 只属于 v2）。两 target 可同编译，命名/目标/ctest 名互不撞。
- **WP-8 动手时的验收判据（本轮不执行）**：每家一笔＝本节映射表逐格落地＋该仓自有门禁全绿＋真机端到端
  一次（mdpad 有 0.1.0→0.2.0 先例可照抄，mote/devcard 无）＋**回退姿势在同仓实测一次**；跨仓影响立跟踪
  issue 只放指针，正文不复制本表。

## 20. 落地轮（dated 2026-12-07 · WP-9 降维兼容第一阶）

- **交付两笔（本地未推）**：`14c9d8e`＝能力面（`SecurityLevel` 双档、`headers`/`AuthChallenge` 私有源缝、
  `update-cancelled`、`electron_compat.h` 别名、`pkg_sign` 三平台、HTTPS 门、错误码 +3）；
  `982cc05`＝**只翻默认**一行（`config.h:64`，回退＝改回 `High`）。次序按裁决落成「能力先落、
  默认后翻、各自可 revert」。**归账勘正**：本车道 WP-9 码笔就是这两笔——早前笔记里的 `e134ced`
  实＝cli WP-B（`fns release` 只读侧）、`7f0929b` 在本仓历史中不存在，引用作废。
- **macOS `SecStaticCode` 探针实证（本机现场，判据来自探针而非文档）**：签名有效→`kSecCodeInfoFlags`
  键存在；未签名→**字典里没有 `flags` 键**（`SecStaticCodeCheckValidity` 退 -67062）；ad-hoc→
  `CS_ADHOC = 0x2`；「带签名但核不了」→flags 有值（0x0）且校验失败（-67056）＝落 **`Untrusted` 而非
  `Unsigned`**；`/Applications/Calculator.app`→`Trusted`；**非代码文件与未签名在 API 上不可区分** ⇒
  形态门必须按扩展名（`.app` only）。`pkg_sign.cpp:83-146` 的分支顺序即按这五条实况写。
- **六把变异锚（逐把：刀落点 → 红的用例与行 → 还原后全量回绿）**：
  | # | 刀 | 红在哪（实测行号） |
  | --- | --- | --- |
  | M1 | `UpdaterService::quit_and_install` 吞掉 `Cancelled` | `cancel_event_test.cpp:155/158/159/160`＋`:184/186`（kind 序列与载荷） |
  | M2 | 绕过 `download.cpp` 成品前的 `verify_package_trust` | `pkg_sign_test.cpp:270`（期望 `PackageUntrusted` 实得值）＋`:271`（成品反向锚：不留可误装文件） |
  | M3 | 反装 Simple 的 keyring 守卫（`!keyring.empty()`→`empty()`） | `security_level_test.cpp`「剥签名: 期望 invalid envelope」＋`:228`（`parse_calls == 0`＝profile 未见未验签字节） |
  | M4 | `const bool simple = true`（High 也吃裸清单） | 单点红＝「high 吃裸清单: 期望 invalid envelope，实际 <value>」 |
  | M5 | `url_is_https` 前缀改成 `http://` | `security_level_test.cpp:104/105/106`＋下游；`pkg_sign_test.cpp:294/295/296`（`InsecureTransport`／`calls == 0`／`last_url.empty()`） |
  | M6 | 默认档改回 `High` | 只有 `#25 security_level` 红（`:309` 值锚、`:323/324/325`、默认档明文清单、`:333`），**其余 111 例仍绿**＝证明默认档判据只由此一处承载（`§11 test_default_tier_is_simple` 的非空设计） |
  每把刀落点后先 `grep` 新串回读证刀在，还原后 `touch` 源文件再跑全量（防 stale `.o` 假绿）。
- **五态势重算（每态势全新 binaryDir，macOS／Release／`ctest -N`）**：三门全关 **88**／仅 v2 **110**／
  v2+SIGN **112**／仅 BACK **99**／三档全开 **123**；差额＝v2 单元 +3（`CMakeLists.txt:549/555/561`）。
  **本行覆写 §18 那条「107／109／120」**——§18 是 WP-7 时代的现测，按 dated 留档不删。
  判例复现＝zsh 不把 `$flags` 分词，一次 configure 传三个 `-D` 时只算了 110（正解＝逐条 `-D`）。
- **ASan 面刷新（本笔实测）**：`build-asan-wp9` 以 `-fsanitize=address -fno-omit-frame-pointer -g` ＋
  链接同旗标 configure；instrumentation 先证后信（`nm` 命中 670 个 `asan` 符号、`otool -L` 带
  `@rpath/libclang_rt.asan_osx_dynamic.dylib`）⇒ v2 全部 **22 例 22/22 Passed**（含 `pkg_sign`／
  `cancel_event`／`security_level`）。旧「ASan 19/19」口径随之作废＝用例数随本笔变 22。
- **本轮文档勘正（写给自己也写给下游：先核再落）**：①「桥接件叫 `PendingTrust`／
  `DownloadPolicyFromOptions`」**不实**＝全仓 0 命中，真源＝`make_download_policy`（`updater.cpp:17-26`）＋
  `PackageTrust`／`PackageTrustPolicy`（`pkg_sign.h:18/52`）；②「`AdHoc` 放行」**不实**＝放行集只有
  `Trusted ∪ Unsupported`（`pkg_sign.h:46-48`）；③「Windows 用 `szCatalog`＋`bVerifySigs=FALSE`」**不实**＝
  实现是泛化动作＋`WTD_UI_NONE`／`WTD_REVOKE_NONE`／`WTD_SAFER_FLAG`（`pkg_sign.cpp:60-71`）；
  ④`service.bus()`→`service.events()`；⑤`.part`→`.partial`；⑥「8 种事件」→9；⑦「同名头以回调写入者
  为准」→无去重（`compose_request_headers`，`http.cpp:25-39`）；⑧`ImmediateOnQuit` 失败**不会**自动改记
  待装标记。文档面落点＝`README{.zh-cn,}.md`、`docs/{,en/}api.md`、`code-wiki/{,en/}{08,10,11}.md`、
  `docs/{,en/}capability-matrix.md` §3.7 的 ①②。
- **仍开的面（勿读成已收）**：WP-8 下游迁移（§19）；v2 的 CI 定账与三平台真机装链；Simple 的 HTTPS 判定
  按请求地址（无 effective URL 可复判降级跳转）；`ImmediateOnQuit`／`RelaunchNow` 不经下载层＝不吃包体签名；
  Linux 恒 `Unsupported`。**架构位裁决**：本轮**不抽 `DownloadStrategy` 类**——`HttpClient::get_stream`
  ＋`on_head`＋Range 头已经是可插拔的取回缝，另立抽象会重测已收口的 WP-4；bsdiff/bspatch 落地时再从这条缝
  抽层。鉴权缝以 `AuthChallenge`（`http.h:41`）形式保留；`files[]` 数组保持不扁平。

## 21. 落地轮（dated 2026-12-07 · WP-10 降维兼容第二阶①：客户端吃 electron `latest.yml`）

- **触发**＝「终极定调」第二阶第①件（吃 electron `latest.yml`，轻量 YAML 解析进 feed 层）。本笔**只做①**，
  第二阶②「傻瓜发布工具」未动。§1 那条「不新增『通道可信』档／不接受裸 `latest.yml`」已在原处加 dated 覆写块，
  归档文字不删。
- **形态裁决（本轮最重要的取舍）**：electron 读取面做成 **`FeedSource` 适配器**，不是编排层的第二个分支。
  适配器把 `latest.yml` 规范化成 v2 **裸清单体**（`schema:2`＋`format:"fns-v2"`＋`version`＋`release_seq`＋
  `files[]`），其余一切沿用现路。实证＝本笔 `git diff --name-only` 对 `updater.cpp`／`manifest.cpp`／
  `download.cpp` **0 行改动**，只新增 `updater/src/electron_feed.cpp`（`CMakeLists.txt:406`）＋两个测试
  （`:566-576`）＋注册（`:570`／`:576`）。理由：WP-3／WP-4／WP-5／WP-9 的信任根锚全部是「编排顺序」级断言，
  在编排里加档位分支＝每一处都要重测；挂在来源缝上则「注入源不绕过验签／不绕过身份」这组既有断言天然覆盖新链路。
- **真源锚点（本笔现测）**：
  | 面 | 锚 |
  | --- | --- |
  | 公开 API：纯转换／选项格／源工厂 | `electron_feed.h:33`（`electron_yml_to_v2_payload`）、`:39-46`（`ElectronFeedOptions`）、`:53`（`make_electron_feed_source`） |
  | 状态机：顶层键→`files` 块→条目字段 | `electron_feed.cpp:120` 起；`in_files` 开合 `:165/:169`；缩进越界 `:189`；`opens_block` 定义 `:114`，用于顶层 `:171` 与条目 `:207` |
  | 地址解析 | `resolve_url` `:60-90`（scheme 原样 `:69-71`、站点根 `:80-82`、目录基准 `:83-89`） |
  | 摘要／体积就地校形 | `digest->size() != 64` `:276`；`parse_uint` `:40-56`（含溢出）＋调用 `:281` |
  | 旧形态兜底 | `:228-234`（无 `files[]` 时 `path`＋`sha512` 合成单格，缺任一即 `InvalidManifest`） |
  | 序号派生 | `electron_seq` `:95-106`（`(major<<32)｜(minor<<16)｜patch`，`minor/patch>0xFFFF` 或 `seq==0` 拒） |
  | 平台盖章 | `:296-302`（`platform`／`arch` 非空才写；盖章的意义＝别平台请求落空而非取首格） |
  | 源的传输门 | `:320-321`（HTTPS）／`:324-326`（`compose_request_headers`→`AuthFailed`）／`:333`（非 200→`HttpStatus`） |
- **YAML 子集口径**＝与发布侧 `scripts/gen_release_manifest.py:read_latest_yml`（`:133-179`）同源，**两处有意分歧**：
  ① 消费侧对**未知标量**宽容跳过（electron-builder 会加 `blockMapSize`／`stagingPercentage` 一类字段；生产侧照旧
  逐键报错，因为发清单的人必须知道自己写了什么）；② 消费侧吃 electron-builder ≤26 的**旧形态**（无 `files[]`）。
  严格性一点没让：`files[]` 之外的任何缩进块、条目内嵌套、裸 `-` 起条目、`files: [ … ]` 行内流式、
  `releaseNotes: |`／`>` 块标量、缺 `url`／`sha512`、非 base64 或长度≠64 的摘要、非十进制／溢出的 `size`、
  预发布版本号（`1.2.3-beta.1`）、`0.0.0`（占用游标哨兵）——一律 `InvalidManifest`，共 19 格逐个钉住
  （`electron_feed_test.cpp:93-151`）。
- **序号口径与代价（如实记）**：`latest.yml` 没有发布序号格，故按版本打包出一个单调值，好让游标／防重放原样复用。
  代价＝electron 谱系**无法表达「同一版本号重发包体」**（那种下发会被判 `AlreadySeen`），必须换版本号或改用自建签名清单。
- **安全水位（与 §20 的两档口径一致）**：electron 清单不签名，故源的 HTTPS 门**不看 `SecurityLevel`**
  （`electron_feed.cpp:320-321`）——明文通道上「改清单」与「改包」无法区分，传输层是这份清单唯一的作者性证据。
  Simple 且宿主登记了密钥、或整档切 High，裸 yml 一律 `InvalidEnvelope`＝适配器不是降级后门（接入面 §9 三格钉住）。
- **用例账（v2 单元 22 → 24）**：读取面 `electron_feed_test.cpp` 七组（`:22/:50/:80/:93/:154/:175/:193`）＋
  接入面 `electron_chain_test.cpp` 三组（`:30/:75/:128`）；公共桩在 `electron_feed_test_support.h`
  （yml 样本 `:38`、序号口径 `:67`、记录请求头的取数桩 `:74`、`parse_as_v2` 通路 `:130`）——
  两 TU 共用同一套构造器，否则「读取面绿」与「整条链绿」各测各的桩。
- **变异锚（七把刀，逐把现测；每把都先证「真重编了 `electron_feed.cpp.o`」再读红因）**：
  | 刀 | 变异 | 红点 |
  | --- | --- | --- |
  | M1 | `if (!digest || digest->size() != 64)` → `if (!digest)` | `FAIL: 摘要长度不对 竟被接受`（`electron_feed_test.cpp:93` 组内唯一红，其余 18 格仍拦得住） |
  | M2 | 盖章条件 `!platform.empty()` → `false` | `:40`（`platform == "windows"`）＋ `:44`（`select_artifact(…, "macos", "arm64") == nullopt`）＝反向锚真承载 |
  | M3 | 源的 HTTPS 门 `!url_is_https(...)` → `false` | 接入面 `:122`（`client->requests == 0`）＋「明文 yml 期望 insecure transport」两格 |
  | M4 | 序号打包去掉 `minor<<16` | 读取面 `:30/:89`＋`FAIL: 1.2.0 序号未前进`；接入面 `:55/:57/:63/:70`（游标三格）＝共 7 格 |
  | M5 | 条目 `opens_block(entry_value)` → `false` | `FAIL: 条目内嵌套 竟被接受`（单格红＝证明该守卫只承载这一格） |
  | M6 | 站点根解析 `origin + out` → `out` | `:75`（`/pkg/app.exe` 解析） |
  | M7 | 旧形态兜底条件 → `true`（等于关掉兜底） | `:84/:85/:87/:88/:89`（旧形态组全红）＝证明兜底分支真被执行，不是死代码 |
  每把还原后 `FEED-RESTORE-RC=0`＋`CHAIN-RESTORE-RC=0`（日志 `/tmp/wp10-mut3.log`）；判例＝首轮 M3/M5/M7 曾因
  `.o` 与源同秒未被重编而读到上一把的残留红，改 `touch -t +20S` 强制时间差后才采信。
- **五态势再算（全新 binaryDir，macOS／Release／`ctest -N`）**：三门全关 **88**／仅 v2 **112**／v2+SIGN **114**／
  仅 BACK **99**／三档全开 **125**（目录 `build-cnt10-*`）。**本行覆写 §20 的 88/110/112/99/123**＝差额恰为
  v2 单元 +2（`CMakeLists.txt:570/:576`），§20 按 dated 留档不删。
- **ASan 面（本笔实测）**：`build-asan-wp10` 以 `-fsanitize=address -fno-omit-frame-pointer -g`＋链接同旗标 configure，
  instrumentation 先证后信（`nm libfns_updater.a` 命中 1800 个 `asan` 符号）⇒ 更新模块 **24 例全 Passed**；
  全量 112 例唯一红＝`cocoa_window_lifetime`（窗口域已知档，与本笔无关）。旧「ASan 22/22」口径随之作废。
- **语义差如实记（勿读成「与 electron-updater 等价」）**：① `stagingPercentage` 被忽略＝渐进发布在 fns 侧不生效，
  客户端一律按「有更新」处置；② `releaseNotes` 只吃单行标量，块标量直接拒；③ 预发布版本号（beta 频道常用）
  不属于三段版本模型⇒该 yml 会被拒；④ blockmap／差量不读（与 §1 同一前提）；⑤ 平台/架构靠宿主盖章，
  fns 不猜文件名——同目录下多平台产物必须像 electron 那样分文件下发（`latest.yml`／`latest-mac.yml`／`latest-linux.yml`）。
- **仍开的面**：第二阶②「傻瓜发布工具」；`docs/updater-electron-comparison.md` 里「README 已宣称吃 electron 链」
  的口径从本笔起才是字面真话（此前只是设计意图）；WP-8 下游迁移与 v2 的 CI 定账不变。
  > dated（2026-12-07 · WP-11 后）：本条「第二阶②」已落地＝见 §22；且本节的 `CMakeLists.txt` 行号
  > （`:406`／`:566-576`／`:570`／`:576`／契约 `:610`／块 `:599-618`）因 WP-11 在 `:102` 插入两行而整体 **+2**，
  > 现测值见 §22 的锚点表。§21 正文按 dated 留档不删。

## 22. 落地轮（dated 2026-12-07 · WP-11 降维兼容第二阶②：发布侧 keyless 通道）

- **触发**＝「终极定调」第二阶第②件「傻瓜发布工具」。落点解读：客户端默认档早在 WP-9 翻成 `Simple`（零凭据），
  而发布侧 `fns release` 仍硬要 `fns-sign` ＋ `secret_key_ref` ＋ 64-hex 公钥＝**开箱可用只在读侧成立**。
  本笔把发布侧补齐到同一水位＝`[release] trust_tier = "simple"` 且不配私钥引用 ⇒ 零凭据发版，缺省档一字不动。
- **形态裁决（本笔最重要的取舍）**：**不动信任顺序，只换「清单可信那一格」的证据来源**。
  `plan → build → package → sign(binary) → manifest → sign(manifest) → verify → 交互门 → upload → tag → publish` 的
  阶段序列、状态表续传、服务端 digest 判等、交互门位置全部沿用；keyless 只在 `sign(manifest)`（如实出声跳过）与
  `verify`（改核裸清单三件）两格分档。实证＝本笔 `git diff --name-only` 对 `release_stages.cpp` 的
  `plan/build/package/upload/tag/publish` 与 `release_remote.cpp`／`release_secret.cpp` **0 行语义改动**。
- **拆文件而非放宽闸门**：`release_stages.cpp` 原 497 行已贴 500 行闸，本笔要加两档分支＝必炸。
  清单可信那一格（`sign(manifest)`＋`verify`＋产物名映射）独立成 `tools/cli/src/release_trust.cpp`（212 行），
  母文件降到 396 行；`check_line_limit.py` 仍 `OK: all first-party sources <= 500 lines`，**未加任何豁免**。
- **两档互不借道（判定式只有这一处）**：`ReleaseConfig::keyless()` ＝ `trust_tier == "simple" && secret_key_ref.empty()`。
  于是 `simple` ＋配了引用＝仍是全签全验（「能签就签」，本档不提供绕过签名的路）；`high`／缺省＝既有必填口径；
  拼错的 tier（含 `Simple` 大小写）**停手报「取值非法」**，静默回落等于把无凭据通道悄悄变成有凭据通道，反之亦然。
- **真源锚点（本笔现测，行号对现工作树）**：
  | 面 | 锚 |
  | --- | --- |
  | tier 字段＋keyless 判定式 | `tools/cli/src/release_config.h:26`（`trust_tier`）、`:29`（`keyless()`） |
  | 校验次序（`targets→channel→trust_tier→public_key→tag_prefix→引用探测`） | `release_config.cpp:319-350`：tier 取值门 `:319`、keyless 时公钥可整体留空 `:326-335`、keyless 跳过 §5.1/§5.2 探测 `:341-350` |
  | 前置件分档（缺 `fns-sign`／缺引用只在非 keyless 停手） | `release_pipeline.cpp:95-115`：判定式 `:97`、签名工具门 `:99`、keyless 如实出声 `:114` |
  | keyless 的 `sign(manifest)` 出声跳过 | `release_trust.cpp:132-139`（两分支各打各的理由，绝不静默 no-op） |
  | 裸清单三件核验 | `release_trust.cpp:60-93`；产物名映射 `:97-127`；残留信封反证 `:66-70`；HTTPS 扫描 `:24-56` |
  | `status` 读侧分档 | `release.cpp:133-177`（`payload_names_of`／`status_payload_versions`）、分档点 `:238-250` |
  | `--dry-run` 如实出声 | `release.cpp:53-76`（tier 行＋keyless 下的凭据文案，且不再回显误导性的引用探测注） |
  | 构建注册 | `CMakeLists.txt:102`（新 TU）；发布链两条用例 `add_test(NAME cli_release :1276`／`cli_release_exec :1287`（守卫 `if(TARGET fns-sign)` `:1286`） |
- **用例账（本笔未增删 ctest 用例，只扩两条既有脚本）**：
  `scripts/test_cli_release.cmake:387-409` 新增 17a–17e（17a keyless dry-run 绿＋正向出声锚／17b 缺省档少公钥仍红＝反向锚／
  17c 拼错 tier 必停／17d keyless 里公钥给了就得 64-hex／17e `simple`＋内联明文引用仍被 §5.1 白名单拦）；
  `scripts/test_cli_release_exec.cmake:826-926` 新增 10–14（10 keyless 全链正向锚＋停在交互门前／11 残留信封反证／
  12 与 13 把 version、地址两格红因**分别**钉住（done 列表含 `manifest,sign(manifest)` ⇒ 直接用植入清单，绕开生成器才能单独钉坏）／
  14 同形正向对照＝合格植入清单必过 `verify`，钉住 12/13 的红是「值」不是「夹具路径不通」）。
- **变异锚（七把刀，逐把现测；每把先证构建日志出现被削文件的 `.o`）**：
  | 刀 | 变异 | 红点 |
  | --- | --- | --- |
  | K1 | `stage_sign_manifest` 的 `if (ctx.cfg.keyless())` → `&& false` | `cli_release_exec` 红在 `chain_keyless`＝「keyless 未出声跳过 sign(manifest)」 |
  | K2 | `stage_verify` 的同名分档 → `&& false` | 红在 `chain_keyless`＝「keyless 未走裸清单核验」（并撞反证 B「撞进 high 档断言」） |
  | K3 | 残留信封门 `!manifest_envelopes_of(...).empty()` → `&& false` | 红在 `chain_keyres`＝「残留信封未被拦」 |
  | K4 | 裸清单 version 门 `manifest_version != ctx.cfg.version` → `&& false` | 红在 `chain_kbadv`＝「未拦下清单/tag 版本不一致」 |
  | K5 | 裸清单地址门 `!urls_all_https(...)` → `&& false` | 红在 `chain_khttp`＝「未拦下 http 产物地址」 |
  | K6 | `keyless()` 去掉 `&& secret_key_ref.empty()` | `cli_release` 红在 `tier_keyed`（＝`simple`＋引用被误降级） |
  | K7 | `trust_tier` 取值门 → `&& false` | `cli_release` 红在 `tier_bogus`（＝拼错 tier 静默回落） |
  逐把还原后 `cli_release`／`cli_release_exec` 回绿，日志 `/tmp/wp11-mut.log`。**本笔新判例**＝K4 首跑读到「刀没生效」的
  假绿：还原构建产出的 `.o` 与下一次 `touch` 同秒 ⇒ `cmake --build` 判无需重编，跑的是上一把的旧二进制。
  固定手法改成 `touch -t $(date -v+30M …)` 推未来＋日志 grep `<file>.cpp.o` 才算落刀，K4 按此复现红并另以手工直调 CLI 二次确认。
- **门禁与回归账**：全新树 `build-wp11`（`FENESTRA_ENABLE_UPDATER=ON`＋`FENESTRA_ENABLE_SIGN=ON`）
  `ctest` **114/114**、三门禁全过（行闸／`format.sh --check` rc=0／`parity OK: 3 篇`）。五态计数与 §21 同值
  （88/112/114/99/125）＝本笔不动 `updater/**`，也不增删用例。**ASan 面本笔未跑**（改动全在 CLI，§21 的
  更新器 24/24 仍是 v2 侧账，不可移花接木成本笔绿账）。
- **文档面（本笔同轮）**：`docs/catchup-release-chain.md` 新增 §3.1（tier 三行表＋校验次序）／§4 keyless 分支段
  （含残留信封与 http 两条反证、`status` 读侧同步）／§11.3（本地账＋边界＋三条判例）；`README.zh-cn.md:15`
  与「一条龙入口」两条要点；`README.md` 首页 tier 段补 keyless；`fns init` 模板 `tools/cli/src/templates_project.cpp:160`
  加注释态 `trust_tier` 行（该文件此前无 `[release]` tier 说明）。
- **仍开的面（不得据本笔推断）**：**CI 定账未收**（未推、未取 per-job 明细）；**Windows 执行链的 keyless 面未跑**——
  CI `windows` job 第一次 ctest 未开 `FENESTRA_ENABLE_UPDATER`，这两条用例在其中根本不注册（§11「未注册 ≠ 走」口径同样适用）；
  **未做任何发版/tag/dispatch**；真机面（Win200／H255）未跑。任何「默认档翻成 simple」都必须另笔且晚于上述实账。

## 23. 指针（dated 2026-12-07 · WP-8 下游迁移映射另文件落文）

- 线 C 产出＝`docs/updater-v2-downstream-migration.md`（逐格映射表／语义差清单／断链复现配方／三档拆单，
  他仓正文草稿在 `/tmp/fns-wp8-*.md`，**未建跨仓 issue、未改任何下游工作树**）。
  本文件 §19 仍是落地轮快照，**历史正文不改写**；两处冲突以新文件的现测覆写为准：
  mote 含 `fns::updater::` 的跟踪源件＝11（＋1 件 CMake 注释，非 9）、异步面多出 `shell/win/updater_win_fenestra_download.inc:46/:48`，
  且本地另有 `dev_card_cpp`（pin `3458fef`，2 源件）与 `devcard2`（pin `4d82027`，10 源件）两家 v1 消费方——
  pin 均早于改名笔 `4809c8e`⇒breaking 只在抬 pin 时兑现。**本笔不执行 §5 配方，等迁移词。**


## 24. 落地轮（dated 2026-12-07 · WP-12 v2 异步取包面＝mote 迁移硬门）

- **裁定＝路线①（薄封装落地），不取路线②（把线程逻辑交给宿主）**。理由三条，都可回源：
  ①v2 同步面已把异步所需的两条缝都留好了（`download.h:26` 的 `DownloadProgress`＋`std::stop_token`
  形参，`download.h:57-61`），封装只需一个线程＋一个停止令牌，代价远小于把同一件事写进每个宿主；
  ②mote 的更新链整条建在 v1 `download_async`／`AsyncDownload`（`updater-back/include/fns/updater_back/updater.h:61/97`）
  上，缺格＝迁移硬门（线 C 的 `docs/updater-v2-downstream-migration.md` 把那些格全标成③＝等本笔）；
  ③若走②，「取消不发 error」「进度终态次序」这类语义会在每个宿主各抄一遍，本仓用例再也钉不住。
- **落地面（三新件＋两处登记，零改既有函数）**：`updater/include/fns/updater/async.h`（91 行，声明面）、
  `updater/src/async.cpp`（156 行，实现）、`updater/tests/async_download_test.cpp`（464 行，用例）。
  CMake＝源列表 `:408` 之后插 2 行（`updater/src/async.cpp` 含注释），测试登记块 `:580` 之后插 7 行
  （`add_test(NAME async_download …)` ＝ `:587`）。`git diff --stat` 里 `updater/` 既有文件 0 处修改＝
  **真源仍是 `AutoUpdater::download_update` → `UpdateDownloader::download`**：信任顺序（`updater.h:19-21`）、
  游标推进点、默认档分叉（`updater.cpp:22-23`）一律未动，也没有第二套下载实现（异步面唯一的取包调用＝
  `async.cpp` 里那一次 `downloader.download(...)`）。
- **公开面形状**：`download_update_async(const AutoUpdater&, const UpdateInfo&, AsyncDownloadOptions)`
  → move-only 句柄 `AsyncDownload`，`valid()`／`done()`／`cancel()`／`get()`；
  `AsyncDownloadOptions{platform, arch, on_progress, on_done, bus}`。与 v1 的同名类型**异形**（线 C 已把这条
  记成风险）：v1 是 `struct`＋`task.wait()` 一次性取 `DownloadResult`，v2 是句柄＋`get()` 可重复取
  `std::expected<DownloadResult, UpdateError>`⇒**mote 迁移要改调用形，不是改命名空间就行**（改法归线 C 覆写）。
- **四条语义硬门（逐条有用例，非文档主张）**：
  1. 取消只发 `update-cancelled`，不发 `error`：分路与 `UpdaterService` 已有的三处同规则
  （`service.cpp:176-181`／`:257-260`／`:291-300`＝`Cancelled`→`emit_cancelled`，其余→`emit_error`）；用例＝②块，反向锚＝事件序列里 `error` 格子 0 命中。
  2. 异步结果与同参同步结果逐格同值：用例＝①块，同脚本两次运行比 `bytes`／`digest`／`path.filename()`／
     落盘字节／**整条进度序列**；失败面（503）另比「错误码＋`delivered`＋请求数＋`.partial` 残留数」四格同值。
  3. 析构不悬挂：线程只持 `UpdateDownloader` **副本**（其成员＝`shared_ptr<HttpClient>`＋目录＋策略，
     `download.h:66-69`）与清单副本，故 `AutoUpdater` 先析构仍能出成品（用例④）；句柄析构＝
     `request_stop()`＋`join()`，且门从未放行时终态回调只能在这次 join 里走完（用例⑤＝排空的正证据）。
  4. 进度终态次序不回退：封装层不判断末次，`received>=total` 仍只在摘要校验通过后由下载层发
     （`download.h:24-25`），用例钉「末次进度恰一次且排在 `downloaded` 格子之前」。
- **锚点换算表（本笔对 `CMakeLists.txt` 的唯一影响面＝插了 9 行）**：

  | 旧锚（钉 `cad7af4` 的树） | 新锚（本笔之后） | 说明 |
  | --- | --- | --- |
  | `CMakeLists.txt:1-408` | 同值 | 含 v2 源列表开头 `:381` 与 `updater/src/electron_feed.cpp:408`，未动 |
  | `CMakeLists.txt:409`（源列表收尾 `)`） | `:411` | ＋2（`async.cpp` 与其注释行插在 `:409-410`） |
  | `CMakeLists.txt:420`（`fns_apply_warnings(fns_updater)`） | `:422` | ＋2 |
  | `CMakeLists.txt:428-578`（updater 测试块，含 `add_test(NAME error …)`＝`:428`、`electron_chain`＝`:578`） | `:430-580` | ＋2 |
  | `CMakeLists.txt:579`（`if(FENESTRA_BUILD_TESTS)` 的 `endif()`） | `:588` | ＋9（新用例登记 7 行插在 `:581-587`） |
  | `CMakeLists.txt:581`（updater 模块 `endif()`）／其后全文件 | `:590`／＋9 | 文件总行数 2020 → 2029 |

  **线 A／C／D 文中凡引用 `CMakeLists.txt:409` 及其后的行号，按上表重算**（换算只有一条规则：≤408 不动，
  409-578 加 2，≥579 加 9）；用例数与五态势的账不受本笔影响（除下面那条 +1）。
  ⇒ dated 指针（2026-12-07 · 主线定账轮补）：本句**按现况订正于 §24.1**＝`async_download` 随 `FENESTRA_ENABLE_UPDATER`
  注册，**凡含 v2 的档各 +1**（五档实测 88／113／115／99／126）；此处保留的只是落地轮当时的措辞。
- **实账（本机 macOS／arm64，全新 binaryDir `build-wp12`，未复用 `build-wp11`）**：
  `cmake configure` RC=0；`ctest -N` ＝ **115**（同一棵树去掉本笔＝114，差值恰为本笔的 `async_download` 一例，
  集合差已逐名核对：新增＝`async_download`，无删除）；全量 `ctest` ＝ **100% tests passed out of 115**，
  其中 `Test #30: async_download … Passed 0.32 sec`。ASan 面＝另一全新目录 `build-wp12-asan`
  （Debug＋`-fsanitize=address -fno-omit-frame-pointer`），`nm` 命中 709 个 asan 符号且 `___asan_init`
  为未定义引用＝插桩真生效；`ctest -R "async_download|download|cancel_event|service|events|security_level|electron"`
  ＝ **11/11 Passed**，`async_download` 本身在 ASan 下 0 报错。
- **变异锚三把（都落刀、都回绿；红因均命中点名断言）**：M1 删 `async.cpp` 的 `Cancelled` 分路 → 用例
  `:272/:273/:286`（`update-cancelled` 计数与「无 error 格」）红；M2 删 `download.cpp:261` 的
  `stop.stop_requested()`（取消后 sink 仍收货）→ `:269/:272/:276/:426/:429` 红，含析构排空块；
  M3 削 `async.cpp` 的 `on_progress` 转发 → `:231/:232/:233`（异步／同步进度序列同值＋终态恰一次）红。
  每把都先证 `.o` 重编（构建日志 `Building CXX object …/{async,download}.cpp.o` 行＋产物 mtime），
  还原后 `md5` 复算与变异前逐字同，再跑全量回绿＝115/115。
- **文档面（同笔落地，中英各一份对齐）**：`docs/api.md` §11 与 `docs/en/api.md` §11 各加一行头文件表
  （`async.h`＝`download_update_async`／`AsyncDownload`／`AsyncDownloadOptions`／`DownloadDone`）＋一段
  「**异步取包面（WP-12）**」／“**The async download surface (WP-12)**”，写在下载与断点续传段之后、待装标记段之前；
  `docs/updater-electron-comparison.md` §9 条 1「**无异步下载面**」下加 `dated 处置（2026-12-07 · WP-12）` 覆写行（历史正文保留），
  本文件 §19 两处「v2 无异步变体」也各加一条 dated 复核。**段内每条断言只写用例真钉得住的格子**：请求数那格
  实测口径＝异步与同参同步的 `requests`／`delivered` 逐格相同（用例⑤），**不是**「失败自动重取 N 次」——
  `download.cpp:24` 的 `kMaxAttempts = 2`，且非 416 的 HTTP 状态在 `download.cpp:296-307` 直接终态返回＝**503 不重试**，
  故文档不写重试次数。
- **门面对账（本仓**没有** `scripts/quality.sh`，别照其它仓的口径引它）**：`python3 scripts/check_docs_i18n_parity.py`
  ＝`OK: 3 篇中英文档对共享同一份代码片段真源`；`python3 scripts/check_line_limit.py` ＝`OK: all first-party sources <= 500 lines`
  （新件实测 91／156／464 行，都在闸内，无需拆 TU）。格式面＝`scripts/format.sh` 的受检范围只有
  `include/fns/kernel/`、`include/fns/command_runtime.h`、`src/kernel/`、`src/platform/`（脚本 `:25-26`），**`updater/` 不在其内**；
  同族既有件同样未按 clang-format 归一（现测 `updater/src/download.cpp`／`updater/tests/download_test.cpp`／
  `updater/tests/cancel_event_test.cpp`／`updater/src/electron_feed.cpp` 皆 `--dry-run --Werror` 报格式差，
  `updater.cpp`／`download.h` 干净）⇒ 本笔**不重排格式**，以免动摇上面已实测的变异锚行号；入库轮若要归一，
  §24 与本节行号引用须一并重算。
- **边界与未测（不得据本笔推断）**：账只在本机 macOS／单进程内，**Windows 与 Debian13 真机面未跑**，
  `AsyncDownload` 在 MSVC 下的 `<thread>` 行为只有编译面证据（CI 未推，本笔不 push）；`UpdaterService::tick()`
  仍是同步入口（`:69`），本笔没把服务层搬到异步；一次调用一条线程，没有池化与并发上限（宿主自己控）；
  `bus` 非空时宿主须保证 bus 比句柄活得久（与 `UpdateEventBus::Subscription` 同规）；
  真机端到端（mote 侧接线）＝线 C 的③档，本笔只交付可抄的形状与语义，不改任何下游工作树。

### 24.1 五态势计数按实测覆写（dated 2026-12-07 · 主线定账轮，钉 `ce63e02`）

- §24 那句「用例数与五态势的账不受本笔影响（除下面那条 +1）」**按现况订正**：`async_download` 随
  `FENESTRA_ENABLE_UPDATER` 注册 ⇒ **凡含 v2 的档各 +1**，不含 v2 的两档才不动；§24 只测了 `v2+SIGN` 一档。
- 五档全新 binaryDir 实测（macOS／arm64／`CMAKE_BUILD_TYPE=Release`／`ctest -N`）：三门全关 **88**／仅 v2 **113**／
  v2+SIGN **115**／仅 BACK **99**／三档全开 **126**。对 §22 的 88／112／114／99／125 ＝ 含 v2 的三档各 +1、
  其余两档逐字不变 ⇒ 本行把该结论从算术推导升格为实测。configure 目录为 `/tmp/fns-ladder-{off,v2,v2sign,back,all}`，
  验毕即删（重建配方＝上面五档旗标逐条 configure，不写进仓内）。
- 计数纪律：此后凡报用例数必须带**档名＋旗标**；写「登记值」而不带档＝不可复核，不得入正文。
- 多旗标 configure 的 zsh 判例：`$var` 不分词 ⇒ `cmake … $flags` 传两个以上 `-D` 时只有第一个生效
  （本轮首跑把 `v2sign`／`all` 都读成 113，是假账）。多旗标一律字面量展开，报计数前先证目标档真在 cache 里。
- 同轮锚点定稿（`ce63e02` 后 `CMakeLists.txt` ＝ 2029 行，主线逐格现测）：`feed:504`／`security_level:555`／
  `electron_chain:580`／`async_download:587`／契约 `release_chain_v2:621`／BACK 门 `:1647`／`update_back` e2e `:1741`。

## 25. 真机取证轮（dated 2026-12-07 · 线 D：三块真机账分列，只追加不删 §22 原账）

- 证据面＝`docs/evidence/fns-updater-real-20261207/`（41 件＋`MANIFEST` 可 `shasum -a 256 -c` 逐件复算）。
  **源基线**：三台与本机均跑同一 tar 快照 `e0ec3aba5a8a0db0e0b18c87d445438ac5bc1a3675d6e07fbc0c81c9e495b068`
  ＝`git archive 5f2a3e2…`（1308 文件；两台 Windows 上用 `certutil` 复算同值＝三台同源是实证）。
  **本账只钉 `5f2a3e2`**：落账时本机 HEAD 已连进 7 笔（顶 `e48649e…`，现测），其中 `aaa1f12`（线 A
  注入源凭据门，动 `updater/src/feed.cpp`＋`feed.h`）与 `ce63e02`（WP-12 异步取包面）在本轮快照之后
  ⇒ 凭据门与 `async_download` **不在本轮任何一格内**，勿移花接木。
- **① Windows keyless 执行链＝判据三条齐，且两台 Windows 独立复现**：
  全链跑到交互门前（`sign(manifest): 跳过` → `裸清单核过三件（version＋全 https＋payload 非空），seq=3`
  → `交互门: 即将写远端` → `非交互终端且未传 --yes＝停`，停在 `upload-assets` 之前）；
  远端零写取最强形态＝桩 journal 文件**根本不存在**（两条用例各一件 `NO`）；残留信封反证＝手工塞
  `manifest-*.json` 后链停在 `verify` 报「keyless 通道却有…信封残留…停手」，且不进 `裸清单核过三件`、
  不达交互门。tier 五态夹具（`tier_keyless`/`default`/`bogus`/`half`/`keyed`）逐条 stdout 已入库。
  回归账：Win200 `#83 cli_release Passed 2.58s`＋`#84 cli_release_exec Passed 30.19s`（真 `fns-sign.exe`
  `2a0c596e…` 在册）；**H255 `#72/#73` 同两本亦 100% Passed（2.93s／29.35s）**＝判据集跨 SDK
  （26100 vs 22621）成立。§22 末句「Windows 执行链的 keyless 面未跑／真机面未跑」自本笔起**结清**。
- **② Debian13 v2 面＝全新 binaryDir 三门全 ON，逐件绿**：GCC 14.2.0、libcurl 传输、zstd、WebKitGTK
  **2.54.3**（机上 `pkg-config` 现测）＋libsecret 使能（configure 回显逐行入库）。选档理由＝一册同压
  v2 单元（门 `CMakeLists.txt:380`，注册 `feed:502`/`security_level:553`/`pkg_sign:559`/`cancel_event:565`/
  `electron_feed:572`/`electron_chain:578`）＋契约（`fns-sign` 门 `:586-597`、注册 `:607`）＋BACK e2e
  （门 `:252`/`:1638`，`update_back` `:1731-1732`）；该快照无 `async_download`，故 v2 单元是 **24 项**
  而非 §24.1 口径的 25 项。结果＝v2 单元 **24/24 Passed**、`release_chain_v2 Passed 0.34s`、
  `e2e_update_back Passed 1.24s`（`xvfb-run -a`）、策略 6 项机上直跑 ALL PASS。
  **Xvfb 不给像素证据**（手法真源既有判例）⇒ 本账只交断言面，未做注入桩／观感取证。
- **③ 安装策略三平台各一格（代码路径全实机）**：Windows `service_policy_test.exe ab931440…`／
  Linux `c2e8e246…`／macOS `95d80349…` 三格 ALL PASS，断言集＝默认 `DeferredAtStartup` 只写标记且
  `apply_calls==0`＋零事件、`ImmediateOnQuit` 装完 `[applying, applied]` 且不留重复标记、
  `RelaunchNow` 空目标 `ApplyUnsupported`＋`apply_calls==0`（反向锚）、三处无策略/失败/缺策略不得静默成功。
  macOS 同轮补强：24/24 含 `manifest` ＋契约＝**25/25 Passed 且无任何规避旗标**（对照 ①② 的 D1／D5），
  即下述 D2／D3 是 Windows 专属而非跨平台通病。**待真人格子（不得用 CI／本机代称）**：三台的
  「重启后补装是否真起来」「GUI 会话内安装的同意框与首启新版本」「Debian 真桌面自启与真合成器透明」
  「装完是否真起了新版本」（本轮只到 marker 写入与 apply 调用面）。
- **真机撞出的五条缺陷（只记账，本笔未改一字节源）**：
  - **D1** `updater/src/pkg_sign.cpp:57` 用 `file.pgKnownCertificate`，SDK 22621（`wintrust.h:217`）与
    26100（`wintrust.h:220`）均已名 `pgKnownSubject` ⇒ 未加旗标的 Windows v2 构建**编不过**，两台复现。
  - **D2** `updater/tests/manifest_test.cpp:101`／`:114` 的 `R"({"a":"\uD83D\uDE00"})"` 在 MSVC 19.44
    报 C3850，**`/utf-8` 已实测不是解**（H255 带旗标仍同三错）⇒ Windows 上 `manifest_test.exe` 无产物，
    Win200 v2 单元只能 **23/24**（`#22 Not Run`）。
  - **D3** `release_chain_v2` 在 Windows 两机同点失败＝`release_chain_v2_probe.cpp:141 taken.has_value()`，
    **根因已实测非推断**：隔离副本插一行 DIAG 后回显 `err=package untrusted`＋
    `asset=…windows-x64-unsigned.exe`＋`trust=0`。机制＝`config.h:64` 默认 Simple → `updater.cpp:22-24`
    置 `RequirePlatformSignature` → `download.cpp:154` 落地前核包体签名 → `pkg_sign.cpp:43-46` 对 `.exe`
    为真 → 桩包过不了 `pkg_sign.h:46-48`。Linux（`:150-153` 恒 false）／mac（`:85-87` 只认 `.app`）落
    `Unsupported` 放行故绿。⇒ **契约用例的夹具形态与档位不自洽**（该行为本身在 `pkg_sign_test.cpp:270`
    是正向断言），修法四选一等后续码笔；本轮不动源。
  - **D4** `e2e_update_back` 在 Win200 ＝ `***Skipped`（SSH services 会话无桌面，`e2e_guard` 返 77）：
    测设事实而非产品红，Windows 真机 GUI 端到端**未收**，归入 ③ 的待真人格。
  - **D5** `pkg_sign.cpp:31` 的 `extension_of()` 在 Linux `#else` 分支无人用 ⇒ `-Werror=unused-function`
    红，本轮以 `-Wno-unused-function` 规避（mac／Windows 两支都用到它，只在 Linux 显形）。
- **连带口径问题（本笔只上交裁定，不改文档口径）**：Windows 发布物现为 `-unsigned`（本轮 keyless 链里
  亦实测 `sign(binary) windows authenticode: skipped(no-credential)`），而客户端默认 Simple 档在 Windows
  对 `.exe` 要求包体签名 ⇒ 一旦下游接默认档，**自家未签 Windows 包会被自家更新器拒**。现测 `git grep`
  ＝仓内除 `tools/cli/src/release_config.h:23` 注释外无任何调用点设 `security_level`（下游尚未接入），
  故影响面暂只在未来狗粮。结法＝「Windows 包上 Authenticode」或「文档写明 Simple 档在 Windows 需已签包，
  未签场景须宿主显式降 `High`」二选一，须另笔且晚于真机验收。
- **仍开的面（不得据本笔称绿）**：CI 面本笔未推未取 per-job（§22 口径不变）；未做任何发版／tag／dispatch／
  仓库变量写入；D1／D2／D5 的修法是码笔活，本轮只交付证据；真机残项目录清单见 `README.md` 末段（逐项裁后删）。

## 25.1 落账后的修复笔指针（dated 2026-12-07 · 只追加，§25 原账一字不动）

§25 交付的是**修前树** `5f2a3e2` 的原证；本笔取证轮未改一字节源。落账之后，同一批缺陷在主干各自落地：

| §25 条目 | 主干笔（现测 sha） | 落法 |
| --- | --- | --- |
| D1 `pgKnownCertificate` | `25e80a2402fe…` | 成员名更正为 `pgKnownSubject`（值与语义不变），不再需要 `/D…` 规避位 |
| D2 代理对夹具 C3850 | `25e80a2402fe…` | 两处 raw 串改转义普通串，喂解析器的字节序列逐字不变 |
| D5 Linux unused 助手 | `25e80a2402fe…` | `extension_of()` 收进 `#if defined(_WIN32) \|\| defined(__APPLE__)`，无压警告旗标 |
| D3 契约档位串面 | `20a1c0bcc057…` | 探针取包腿显式 `High`（走 `DigestOnly`），不在用例加平台 `#if`、不改夹具扩展名 |
| D3 的 harness 红 | `22102735f701…` | 捕获口径退回 `OUTPUT_VARIABLE` 的 GBK 重编码坑，改 `OUTPUT_FILE`＋`file(READ)` |
| §25 连带口径 | `4572a869b91f…`（CLI 出声）＋`1ca1bbc21448…`（中英 api 段） | 未签 Windows 包在发布现场补一行预警＋两条出口写进文档真源 |

**修后面的账不落在此处**：`2210273` 的正文自述 H255 契约用例修复后 `Passed`（含变异锚），那是**该笔自己的取证**，
非本轮复跑。本目录 `win200-*`／`h255-*` 日志仍是修前树证据，其有效性正是那些修复笔的来处。

**因此 §25 末段「仍开的面」按修后 HEAD 收窄为三条**（引用本节前先核这三格是否已有人收）：

1. 修后 Windows 全新 `binaryDir` **无规避旗标**复编（验 D1／D2／D5 的刀真落）＋ v2 单元 Windows 全量（修前＝23/24）；
2. 修后 Windows keyless／tier 链在新 HEAD 复跑（§25 ① 的账钉 `5f2a3e2`，源改后未重取）；
3. §25 ③ 的「待真人」格子一格未动，Windows 真机 GUI 端到端（D4）仍开。

CI 面（per-job）本轮仍只在推后才可取；本笔追加不改变「未发版／未 tag／未 dispatch／未设仓库变量」的硬禁区实况。

## 25.2 CI 面收账（dated 2026-12-07 · 把 §25.1 收窄出的三格逐一闭合）

- **残项 1（修后 Windows 全新 binaryDir 无规避旗标复编＋v2 全量）＝已闭合**：`0934bcd` 的 CI windows
  `Package build` 面实测 **`100% tests passed, 0 tests failed out of 131`**（run `47829379337` step9，
  `release_chain_v2 #42 Passed 0.56s`／`cli_release_exec #85 Passed 35.39s` 日志锚），step6 Build 的
  `C2220`／`C4127` grep＝**0 命中**——D1／D2／D5 的修法与 `0934bcd` 的 C4127 结构修一起，在 MSVC 上
  **首次真编通过**（此前 v2 的 Windows 面从未进过任何 CI 的编译格子）。
- **残项 2（修后 Windows keyless／tier 链复跑）＝CI 面闭合**：同 run 的 `release_chain_v2`＋`cli_release_exec`
  两锚即 §25 ① 那条链在修后树上的 CI 等价格；**真机交互门前的那段仍以 §25 ① 的 Win200／H255 实测为准**，
  CI 绿不代称真机。
- **残项 3（待真人格子）＝不变**，一格未动。
- **新判例（压警告旗标是负债）**：本取证轮早前在两台 Windows 上用 `/wd4127` 规避构建，恰把
  `cancel_event_test.cpp:127` 的常量条件 `CHECK` 藏住；撤旗标后 CI 首次真编即 `C4127`→`C2220`（/WX）
  红两格（run `47826472586`／`47826472565`，唯一违例点，红原行在证据目录）。修法取结构＝别名锚改
  `static_assert`（笔 `0934bcd`），不加压警告旗标。
- 帐面＝`docs/evidence/fns-updater-real-20261207/ci-perjob-{01bb273,0934bcd}.txt`：两轮 publish 均
  `completed/skipped`、指向两 sha 的 tag 均 0，硬禁区（不发版／不 tag／不 dispatch／不设仓库变量）无违例；
  `01bb273` 的 docs 红由本仓 `01bb273` 笔自身的 api 反引号修法闭合（deploy success），与更新器无涉。

## 26. 指针（dated 2026-12-07 晚 · 线 C 收笔后的主干推进覆写，只追加）

- 线 C 的 `docs/updater-v2-downstream-migration.md` 已按现测 main `bcb3418` 追加四段 dated 复核，
  不改写其 §0／§4 原账：§1.1（锚点位移清单：`CMakeLists.txt` include 行 `:410→:412`、`config.h`
  `security_level`／`auth` `:62/:66→:64/:68`、BACK 档首个 `if` `:252→:253`）、§4.11.1（**本文件 §24 落地后
  ③ 档全部改判 ②**，逐格改法见 `~/fns-wp8-drafts/fns-wp8-mote-async.md`，并补一条 §24 未列的语义差＝
  v2 树 0 命中 `max_attempts`，正向对照 `updater-back/include/fns/updater_back/updater.h` 2 命中 ⇒
  mote `shell/win/updater_win_fenestra_download.inc:46` 的三次重试无对应物）、§6.1（跨仓正文真源从
  `/tmp` 改到 `/Users/lin/fns-wp8-drafts/`＝原 `/tmp` 七件连同审计脚本被清扫，归属未明，已重建）、
  §8（三面 run 本笔自算＝CI／Release／docs 三本对 `bcb3418` 均 `completed/success`＋两侧 0 tag 指向该 sha；步级 publish 明细归线 D 台账）。
- 本笔同样**未执行**迁移映射 §5 的任何断链配方，未改他仓工作树，未 push／tag／dispatch。

## 27. `CMakeLists.txt` 行号换算＝四张面（dated 2026-12-07 · 主线收口，真源入仓）

> 立此件的原因：此前的逐格换算表只存活在 `/tmp/fns-cmake-shift-20261207.md` 里，已随授权清扫轮消失（同类断链还有
> `/tmp/fns-wp8-async-downstream-draft.md` 与 `/tmp/wp8-audit/`）。凡文档里的「真源／权威表／交接件」一律落仓内路径。

下面每一格都是在 `ad94641`（现测 HEAD）上对多棵树直接 `grep -n`／`git show --numstat` 量出来的，不是换算推算：

| 面 | 触发笔 | hunk 头（`git show <笔> -- CMakeLists.txt`） | 规则 | 净增删 | 该面后总行 |
|---|---|---|---|---|---|
| 0 | 文档基线 `01e8245` | — | — | — | 1978 |
| 1 | WP-9 `14c9d8e`／WP-10 `84ff572`／WP-11 `3fd4b73` | 多段 | `01e8245` 时代的引用**先过此面** | +26−1／+15／+2 | 2020（＝`ce63e02^`） |
| 2 | WP-12 `ce63e02` | `@@ -406,6 +406,8 @@`、`@@ -576,6 +578,13 @@` | ≤408 不变／409–578 +2／≥579 +9 | +9 | 2029 |
| 3 | #33 `795d0c5` | `@@ -1998,7 +1998,10 @@` | ≤2000 不变／原 `:2001`（`set(CPACK_PACKAGE_VERSION "0.1.0")`）被 4 行替换＝现 `:2001-2004`／**≥2002 各 +3** | +4−1 | 2032 |
| 4 | `b1f25a7`／`384479e`／`ad94641` | 无 | 对 `CMakeLists.txt` **0 变化** | 0 | **2032（＝HEAD）** |

### 27.1 逐格真值（三棵树各自 `grep -n`，非由上表外推）

| 字面串（整行首匹配） | `01e8245` | `ce63e02` | HEAD `ad94641` |
|---|---|---|---|
| `option(FENESTRA_ENABLE_UPDATER "` | 378 | 380 | 380 |
| `option(FENESTRA_ENABLE_UPDATER_BACK` | 250 | 252 | 252 |
| `updater/src/feed.cpp` | 392 | 395 | 395 |
| `updater/src/async.cpp` | 无 | 410 | 410 |
| `add_test(NAME async_download` | 无 | 587 | 587 |
| `add_test(NAME release_chain_v2` | 570 | 621 | 621 |
| `set(FENESTRA_RELEASE_VERSION` | 无 | 无 | 2003 |

### 27.2 本件自带的三条坑（都有实测判例）

- **树文件行数只能用 `git show rev:path | wc -l`**。先 `C=$(git show …)` 再 `printf '%s\n' "$C" | wc -l` 会吞掉末尾连续
  空行，对 `CMakeLists.txt` 恒少报 1。本档曾据此把 2032 记成 2031，并误判线 B 报的 2029「偏 2」——线 B 那个数是对的。
- **`grep -F 'option(FENESTRA_ENABLE_UPDATER'` 会同时命中 `_BACK` 那行**（前缀匹配），曾把 `:250/:252` 的 `_BACK` 行错标成
  v2 门本身。真值见 §27.1：v2 门在 `:378→:380`。引用门号前须排除 `_BACK`。
- **面 2 的规则相对 WP-12 父提交**，不是相对 `01e8245`：源自 `01e8245` 的格子要叠面 1（例：`:378` 的 v2 门→`:380` 属面 1，
  `:570` 的 `release_chain_v2`→`:621` 是面 1＋面 2 之和）。只拿一条「+9」外推会错。

> **dated 锚点校正（2026-12-08 00:05 · 主线）**：`:106` 那句旧 README 契约的锚 `updater/include/fns/updater/updater.h@654efc2:76` 现越界＝v1 已整体搬到 `updater-back/include/fns/updater_back/updater.h:76`（行号同值）。另 `:706`／`:811` 的 `electron_feed.cpp@84ff572:406`／`:408` 是**源列表条目在 `CMakeLists.txt` 的行号**，非源文件行号（现测 `CMakeLists.txt:408` 正是该条，`:406` 为其首次入库笔 `84ff572` 时的位置）。映射与判据见 `docs/updater-electron-comparison.md` §12 末段 dated 块；本稿正文不改写。
