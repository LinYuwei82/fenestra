# 自动更新模块对比：electron-updater × fns_updater v2

> **入库处置（dated 2026-12-07 · 文档面收口轮）**：本稿自本笔起**入库**（此前状态＝未跟踪、是否入库待裁）。
> 入库口径＝`docs/updater-v2-rebuild-plan.md` §21「仍开的面」原文所列三项**照旧开着**：第二阶②「傻瓜发布工具」未动、
> 本稿「README 已宣称吃 electron 链」的口径自 WP-10 起才是字面真话、**WP-8 下游迁移与 v2 的 CI 定账不变**。
> 本笔只补文首处置说明与 §12.8 的 dated 锚点重测，**正文与 §12 各条一律不改写**（含 §12.6 那句「若入库须先按本节把
> 正文一次性对齐」——该条件本轮**未执行**，理由与待裁清单见 §12.8 末段）。

> 状态：**对比稿（2026-12-07 盘上实测，含 §12 勘误与锚点重算）**。本稿不做实现动作；v2 的残项队列以
> `docs/updater-v2-rebuild-plan.md` §17 为准，本稿只回答「与 electron-updater 差在哪儿、差得有道理吗」。
> 对比对象＝**重建中的 v2**（`updater/`，门 `FENESTRA_ENABLE_UPDATER` 默认 OFF，WP-0～WP-7 已落但
> **未推／未 tag／远端 CI 账未收**），与旧档 `updater-back/`（v1）无关。
> electron 侧证据＝electron-builder `master@86ffee83e270`（2026-12-06）内
> `packages/electron-updater`，包版本 **7.0.0-alpha.16**；凡未回源码逐字核的条目一律进 §11「未核项」，
> 不在正文当结论。
> 与 `docs/updater-electron-direction.md` 的分工：那份是 v1 时代的**便利层设计稿**（含已失效的行号锚），
> 本稿是 v2 落成后的**横向对比**；两者体例相同（裁决＋工包），结论冲突时以本稿与 §17 落账为准。
> **行号口径**：本稿 v2 侧全部锚点按本地 main **`01e8245`**（WP-7 文档收口笔）树逐条 `git show` 命中打印复核。
> 落笔同轮另有会话在工作树里改 12 个文件并新增 4 件（含 `pkg_sign.*`／`http.cpp`／**两档信任根**
> `SecurityLevel`／`electron_compat.h`，**全部未提交**）——该批一旦落地会覆写本稿 §1/§3/§5/§9.2/§10
> 的多条结论，逐条处置见 §12.4；本稿正文仍只描述 `01e8245` 的实况。

## 1. 一屏结论

| 维度 | electron-updater（v7.0.0-alpha.16） | fns_updater v2（`01e8245`） |
| --- | --- | --- |
| 形态 | Node/Electron 主进程内的 `autoUpdater` 单例（EventEmitter） | C++23 静态库；对象由宿主自建，无全局态 |
| 开箱即用度 | **高**：默认自动查、自动下、退出时装 | **低**：默认不轮询、不自动下载（§11.1 Q2 裁决） |
| 清单可信 | 裸 YAML，元数据**无 detached signature**；靠 TLS ＋仓库权限 | **Ed25519 签名信封**＋`key_id`＋用途隔离（`updater/include/fns/updater/manifest.h:20`） |
| 回滚防护 | 只挡版本序（`allowDowngrade=false`） | 版本序**＋**`release_seq` 单调游标，回退＝`ReplayDetected`（`updater/include/fns/updater/state.h:56`） |
| 包可信 | **OS 级签名校验**（Windows Authenticode／macOS Squirrel） | 只有清单声明的 `sha512` 复算（`updater/include/fns/updater/install.h:40`） |
| 传输省量 | blockmap 字节差量（默认开） | 无差量；**断点续传四类回退**（默认开） |
| 下发面 | 6 家 provider ＋鉴权头＋跨跳头策略 | `FeedSource` 抽象＋HTTP 一种实现，**无请求头入口**（`updater/include/fns/updater/http.h:43`） |
| 灰度 | `stagingPercentage`（按用户 ID 数值比对） | 无此格 |
| 验证账 | 生态级久经使用 | 本机 120/120＋ASan 19/19＋13 把变异锚；**CI 与真机账未收** |

**净差一句话**：electron 赢在分发便利与生态（provider、差量、灰度、通知、开箱自动装），v2 赢在
**清单这一格可验证性**（签名＋序号＋用途隔离，且顺序纪律有变异锚钉住）。两边各缺对方一格硬能力：
electron 缺「元数据签名」，v2 缺「安装包 OS 签名校验」——最后一格正在被 §12.4 的在途改造补上。

## 2. API 形态

| 语义 | electron（源码位点） | v2（头文件位点） |
| --- | --- | --- |
| 配置注入 | 单例上的可变属性：`autoDownload`／`allowDowngrade`／`autoInstallEvent`（`AppUpdater.ts:168/193/293`） | 构造期聚合：`updater/include/fns/updater/config.h:23` `UpdaterOptions`；调度参数另在 `updater/include/fns/updater/service.h:29` `ServiceOptions` |
| 检查 | `checkForUpdates()` → Promise | `updater/include/fns/updater/updater.h:36` `check_for_updates()` → `expected<optional<UpdateInfo>, UpdateError>`；`nullopt`＝无更新，**错误不返回部分结果** |
| 一站式带通知 | `checkForUpdatesAndNotify(downloadNotification?)`（`AppUpdater.ts:806`） | **无对应物**（框架不内建通知与系统对话框） |
| 下载 | `downloadUpdate()` → Promise<boolean>（异步、可取消） | `updater/include/fns/updater/updater.h:40` `download_update()`＝**同步**＋`std::stop_token`；下载器本体 `updater/include/fns/updater/download.h:35` |
| 装并重启 | `quitAndInstall(options \| boolean, legacyIsForceRunAfter?)`（`BaseUpdater.ts:262`） | `updater/include/fns/updater/service.h:86` `quit_and_install()` 按 `InstallPolicy` 三档分派 |
| 启动补装 | `installPendingUpdateIfAvailable()`（`AppUpdater.ts:257`）＋ `"onNextLaunch"` 自动装 | `updater/include/fns/updater/service.h:90` `install_pending_at_startup()`（宿主启动早期显式调；`updater/include/fns/updater/install.h:52`） |
| 事件订阅 | `on(event, handler)`（Node EventEmitter） | `updater/include/fns/updater/events.h:71` `UpdateEventBus::subscribe()` → `shared_ptr<Subscription>`，**析构即退订**；`unsubscribe()` 幂等 |
| 后台调度 | 隐式（内部节流） | 显式：`updater/include/fns/updater/service.h:69` `tick()` 同步入口＋`start()/stop()`（`:75`）定时器线程，`poll_interval==0` ⇒ `start()` 返回 false |

## 3. 事件流映射

`types.ts:159` 的事件集：`checking-for-update`／`update-available`／`update-not-available`／
`update-cancelled`／`download-progress`／`update-downloaded`／`error`／`login`。

| electron | v2（`updater/include/fns/updater/events.h:22`） | 备注 |
| --- | --- | --- |
| `checking-for-update` | `checking` | 都在网络动作之前 |
| `update-not-available` | `up-to-date` | 同义 |
| `update-available` | `available` | v2 的 `available` 语义更强：**已过信任根**的候选 |
| `download-progress` | `download-progress` | v2 载荷只有 `received`/`total`（`updater/include/fns/updater/events.h:56-58`）；electron 是 `ProgressInfo`（含百分比与速率，字段名见 §11.3） |
| `update-downloaded` | `downloaded` | v2 钉「末次进度上报与 `downloaded` 都只在校验通过之后」（`updater/include/fns/updater/download.h:25` 上方注释 `:22-24`） |
| `update-cancelled` | **缺** | v2 只有 `UpdateError::Cancelled` 错误码（`updater/include/fns/updater/error.h:33`），没有取消事件格（在途已补 `UpdateEventKind::Cancelled`，见 §12.4） |
| `login` | **缺** | v2 无交互式鉴权缝（与 §9.2 同源） |
| — | `applying`／`applied` | electron 无此两格；v2 因 `DeferredAtStartup` 需要「补装发生了什么」的可观测量 |

## 4. feed 与清单格式

| 点 | electron | v2 |
| --- | --- | --- |
| 取几个文件 | `getChannelFilename` ＝ `` `${channel}.yml` ``（`util.ts:34`），Generic provider 只取该渠道文件；平台后缀规则见 §11.2 | **单份** `manifest-feed.json` 覆盖三平台×多形态，渠道内嵌在 payload 里 |
| 外层结构 | 裸 YAML/JSON，无签名层 | `{"payload","signature","key_id?"}`（`updater/include/fns/updater/manifest.h:20`）；验签**只对 payload 原始字节**（`updater/include/fns/updater/keyring.h:56-57`） |
| 摘要 | `sha512`（base64）＋ `blockMapSize` | 同形 `sha512_b64`（`updater/include/fns/updater/manifest.h:60`）；无 blockmap 格 |
| 多产物 | `files[]`（url/sha512/size） | `files[]`（url/sha512/size/**platform/arch**）——平台/架构进清单，由宿主显式给探测值（`updater/include/fns/updater/download.h:43`） |
| 选择规则 | provider/updater 各自匹配 target | `updater/include/fns/updater/manifest.h:95` `select_artifact` 取**第一个**匹配项＝顺序契约；发布链按「同平台可安装形态在前」定序（`scripts/gen_release_manifest.py:14`） |
| 身份/谱系 | 无「认领」概念 | `schema==2` ＋ `format=="fns-v2"` 才认领（`updater/include/fns/updater/manifest.h:55`，身份判定 `:45`）；v1 清单＝`UnsupportedSchema`，绝不按 v2 语义解释 |
| 版本语义 | semver 全套（预发布、`allowPrerelease`） | **恰好三段纯数字**，不 trim、不带 `v`、无预发布位（`updater/include/fns/updater/version.h:13`） |
| 灰度 | `stagingPercentage`（`AppUpdater.ts:843`，默认逻辑见 :666） | 无 |
| 迁移入口 | — | 发布链 `gen_release_manifest.py --from-latest-yml` 读现成 electron feed；**客户端零 YAML 解析器** |

## 5. 信任根：两栏的对称差

**v2 强（且都有用例＋变异锚，不是文档声明）**：

1. **顺序纪律**：取信封 → 解 base64 → 验签 → 读身份 → profile 解析 → 渠道 → 游标判定 → 推进游标
   （`updater/include/fns/updater/updater.h:20`）。篡改 payload 时 profile 的 `supports`/`parse` 计数为 0（`trust` 用例①／①b／①c）。
2. **防重放**：序号回退或同序号换包＝`ReplayDetected`；游标 store 自身也拒绝回退（`updater/include/fns/updater/state.h:56`）＝第二道门。
   键含 `format`（`updater/include/fns/updater/state.h:28`），v1/v2 谱系互不污染。
3. **幂等放行**：同序号同版本＝照常返回 `UpdateInfo`（`updater/include/fns/updater/state.h:37`），否则一次下载失败后再也拿不到同一版本。
4. **多密钥轮换**：`KeyPurpose`（Manifest/Appcast）＋`key_id` 选钥（`updater/include/fns/updater/keyring.h:16`／`:44`）；用途不通用；
   空 keyring＝`KeyNotFound`，**没有裸公钥兜底**（`updater/include/fns/updater/keyring.h:32`）。
5. **成品二次复核**：`DeferredAtStartup` 补装前复算摘要，坏包连包带标记一起摘掉且不进入 apply
   （`updater/src/install.cpp:162-177`，`install` 用例 `apply_calls == 0` 反向锚）。

**electron 强**：

1. **安装包 OS 签名校验**：Windows 侧有 `windowsExecutableCodeSignatureVerifier.ts` 并对 pending NSIS 包做
   Authenticode 校验（`types.ts:201`），macOS 走 Squirrel/ShipIt 的签名链。`01e8245` 的 v2 只做 sha512 复算，
   **不经 OS 信任链**（绿树整树替换与 AppImage 原地替换皆然）——该格有在途改造，见 §12.4。
2. **feed 与下载携带凭据**：`headers` ＋ `crossOriginHeaders` 逐跳决定带哪些头（`types.ts:11-18`），
   支持私有仓库与需要鉴权的 CDN；`01e8245` 的清单侧只有 `get(url)`（`updater/include/fns/updater/http.h:43`、`updater/src/feed.cpp:17`）——
   同样在途，见 §12.4。
3. **装失败不硬退**：`cancelQuitOnInstallFailure` 在装不上时取消那次「等安装的退出」并补发 `error`
   （`BaseUpdater.ts:455`）——v2 对应物是 `install_pending_at_startup` 失败保留标记，但**不会**拦住宿主已经走到的退出流程。

**结论**：不是谁全面占优。v2 的取舍是「元数据可验证优先」——清单被替换在 v2 下必然炸在验签或序号上，
在 electron 下只需拿到 CDN 或仓库写权限；electron 的取舍是「交付物可验证优先」——包由 OS 信任链兜住，
清单本身不设防。

## 6. 下载与续传

| 点 | electron | v2 |
| --- | --- | --- |
| 省量手段 | blockmap／bsdiff 字节差量，`disableDifferentialDownload` 默认 false（`AppUpdater.ts:377`）＝**默认开** | 无差量（§1 边界）；省量来自续传 |
| 半截件 | pending 缓存目录 `pending/` ＋ `update-info.json`（`DownloadedUpdateHelper.ts:112/413`），再校验时按新元数据的 checksum 复核（:226） | `<目标摘要前缀>.partial`（`updater/include/fns/updater/download.h:50`）——**按摘要键控**，跨版本拼接无法发生 |
| 续传回退 | 差量失败回全量 ⚠️（细节未逐字读） | 四类全有用例＋变异锚：①服务端忽略 `Range` 回 200 → 就地转全量（`updater/src/download.cpp:208`）；②`206` 回显 `start`≠盘上偏移或 `total`≠清单 `size` → 本段作废（`:233`）；③`416` 且盘长≠声明 → 删前缀重下（`:277`）；④**校验类**失败必删 partial（`:290` 体积／`:302` 摘要）。只有传输类失败与取消保留 |
| 重试上界 | 内部重试 ⚠️ 未核次数语义 | `kMaxAttempts = 2` 有硬断言（`updater/src/download.cpp:23`，`download_verify` 用例钉「一轮续传＋一轮全量」） |
| 缓存清理 | 装完/换代时清 pending 目录（`DownloadedUpdateHelper.ts:313/331`） | **无 TTL/LRU 清扫**＝残项（§9.3） |

## 7. 安装落点与退出时机

| 档 | electron | v2 | 平台可承诺范围 |
| --- | --- | --- | --- |
| 退出不装，下次启动补装 | `autoInstallEvent = "onNextLaunch"` ＋ `quitAndInstall({ waitUntilNextLaunch: true })` 同族（`AppUpdater.ts:241-247`） | **`DeferredAtStartup`＝默认**（`updater/include/fns/updater/config.h:17`） | 三平台都可 |
| 退出前装完再退出 | 默认 `"onQuit"`（`AppUpdater.ts:193`） | `ImmediateOnQuit`（可选） | macOS／Windows 可；**Linux 不可承诺**（会话结束／SIGTERM 只收得到最终通知） |
| 装完直接重启 | `"onQuit"` ＋ `autoRunAppAfterInstall = true`（`:268`） ⚠️ 组合语义未逐字核 | `RelaunchNow`（可选，需宿主先让出单实例锁，`updater/include/fns/updater/apply.h:80`） | 三平台都可，但须宿主配合 |
| 只下不装 | `"manual"`（`AppUpdater.ts:188`） | 策略为空的服务实例＝只查只下，`quit_and_install` 报 `ApplyUnsupported`（`updater/include/fns/updater/service.h:54`） | — |

**值得记的发现**：v2 选 `DeferredAtStartup` 为默认的理由是「Linux 退出路径来不及装」（`updater/include/fns/updater/config.h:13-15` 与
`docs/updater-v2-rebuild-plan.md` §11.1），而 electron 在 v7 里新增的 `"onNextLaunch"` ＋ 启动期
`installPendingUpdateIfAvailable()` 是同一姿势。也就是说，本模块「与 electron 不同」的默认档，如今是
**与 electron 最新形态同构**，只比它早了三档平台硬约束的显式声明。

## 8. 默认值对照（最能说明取向的一栏）

| 开关 | electron 默认 | v2 默认 | 证据 |
| --- | --- | --- | --- |
| 自动下载 | `true` | `false` | `AppUpdater.ts:168` ／ `updater/include/fns/updater/config.h:32` |
| 轮询 | 由宿主自己 `checkForUpdates()`，但装/下全自动 | `poll_interval = 0`＝不轮询，`start()` 不起线程 | `updater/include/fns/updater/config.h:33` ＋ `updater/include/fns/updater/service.h:75` |
| 退出时安装 | `"onQuit"` | `DeferredAtStartup` | `AppUpdater.ts:193` ／ `updater/include/fns/updater/config.h:31` |
| 降级 | `allowDowngrade = false` | 版本低于当前＝`DowngradeRejected`，**且**序号回退＝`ReplayDetected` | `AppUpdater.ts:293` ／ `updater/include/fns/updater/error.h:21-22` |
| 字节差量 | 开 | 无此功能 | `AppUpdater.ts:377` |
| 重复错误上报 | ⚠️ 未核 | `suppress_repeat_errors = true`（同错误码只发一次） | `updater/include/fns/updater/service.h:37` |
| 失败退避 | ⚠️ 未核 | `retry_backoff_base=60s`、`max_backoff=3600s`、抖动 `[0, 退避/8]` 且**纯函数** | `updater/include/fns/updater/service.h:31-35` |

v2 首轮把高副作用行为一律关掉的依据不是保守审美，是仓内既有纪律：**发布链/后台行为开关默认走旧（静默）行为，
翻默认必另笔且晚于真机账**（`docs/updater-v2-rebuild-plan.md` §11.1 Q2）。真机跑通后要翻，也只翻代码默认，
不改本表的「未验证」起账口径。

## 9. v2 当前明确缺口（照 `01e8245` 代码实况，非照设计稿）

1. **无异步下载面**：v1 的 `AsyncDownload`／`download_async`（`updater-back/include/fns/updater_back/updater.h:61/97`）
   在 v2 **不存在**；`download()` 与 `tick()` 都是同步。mote 迁移会直接撞这一格（下游映射表进 WP-8）。
2. **清单侧无请求头**：`HttpClient::get(url)` 无 headers 入口，`StreamRequest.headers` 只服务包下载的 `Range`
   （`updater/include/fns/updater/http.h:27/43`）⇒ 私有仓库 token／需要鉴权的 CDN 目前走不通（在途改造正补这格，见 §12.4）。
3. **partial 无 TTL/LRU 清扫**：只在失败路径删自己那一份（`updater/src/download.cpp` 的 `remove_quietly` 六处），
   跨版本残留会长期堆积。
4. **无 v2 侧 e2e**：`update_smoke` 仍链 `fns_updater_back`（`CMakeLists.txt:1597`，门在 `:1596`，
   e2e 注册 `:1690`）；v2 最接近端到端的是 `release_chain_v2` 契约探针（`CMakeLists.txt:570`）。
5. **能力矩阵归零**：v1 攒的 mdpad 真机 0.1.0→0.2.0 PASS **不能移接到 v2 名下**；三平台退出安装真机各一条未跑。
6. **文档面已收口（WP-7＝tip `01e8245`）**：`README.zh-cn.md:391`／`:553`／`:560` 已写 v2 单份清单＋
   「轮询与自动下载默认关闭」，旧句「不包含自动轮询」在活文档面 0 命中（仅存于 v1 冻结原件
   `updater-back/include/fns/updater_back/updater.h:76`，属历史正文不改写）。
   **残项只剩一处**：`docs/catchup-release-chain.md:16` 仍写 `manifest-<platform>.json` 旧形态。
7. **远端账未收**：本机四态势（v2 单开 109/109、双开 120/120、BACK 单开 99、默认 OFF 88/88）＋ASan 19/19
   不代称 CI 绿——无推送授权，`docs/updater-v2-rebuild-plan.md` §17 明记此点。

## 10. 为什么故意不像 electron

- **不做 provider 生态**：只留 `FeedSource` 可插拔缝（`updater/include/fns/updater/feed.h:15`），不内置 GitHub/GitLab/Bitbucket/Keygen。
  首轮真源只有一个自家 URL；provider 多一个就多一条「清单从哪来」的信任路径。
- **不做 blockmap**：包体几百 KB～几 MB，省带宽≈0，换来全模块最大的一处解码器攻击面。
  重开条件＝某狗粮应用交付包实测 ≥ 50 MB，或带宽受限下发成为一等需求。
- **不接受裸 `latest.yml` 作真源**：与「信任根不降级」互斥；electron 字段语义只作为信封内字段命名
  与发布链输入格式存在。（该边界正在被 §12.4 的 Simple 档重新裁量——注意它补的是「无签名清单体」，
  仍然不是「直连第三方 electron CDN」。）
- **纯函数调度与同步 `tick()`**：为把轮询/退避灌进用例（不必真等 24h），也让同一次失败在任何进程里
  得到同一档位。
- **不内建通知与 UI**：`checkForUpdatesAndNotify` 那一格留给宿主；框架只提供事件流。

## 11. 未核项（勿据本稿断言）

1. S3／Spaces provider 的现状（不在 `src/providers/` 目录内，疑已独立成包）。
2. `latest-mac.yml` 一类**平台后缀**文件的产生规则（只核到 `` `${channel}.yml` `` 这一层）。
3. `ProgressInfo` 的确切字段名（定义在 `builder-util-runtime`，未读）。
4. 差量失败回全量的具体分支与重试上界。
5. macOS 公证／ShipIt 校验链的细节；v6（electron-builder 26）时代 `autoInstallOnAppQuit` 的完整语义。

## 12. dated 勘误与在途（2026-12-07）

1. **「v1 与 v2 的包都只有 sha512，OS 级签名两栏都缺」＝失实**。Windows 侧 electron-updater 有
   Authenticode 校验件并对 pending 包复核（`types.ts:201`）。本稿 §5 按「清单签名 × 包签名」对称差重写。
2. **「electron 默认 `autoInstallOnAppQuit = true`」＝版本口径过时**。v7.0.0-alpha.16 已移除该属性，
   改为 `autoInstallEvent: "manual" | "onQuit" | "onNextLaunch"`（默认 `"onQuit"`），旧属性只是兼容垫片
   （`AppUpdater.ts:217-237`）。本稿 §7/§8 按新枚举写，并据此把「v2 默认档故意不同」改写为
   「与 electron 最新形态同构」。
3. 撤回一处过程性说法：对比稿首次给出时把 provider 写成「generic/GitHub/S3/Spaces/Keygen」，
   现按包内实际目录订正为 Generic/GitHub/PrivateGitHub/GitLab/Bitbucket/Keygen（§11.1 留残项）。
4. **在途改造（dated 2026-12-07 本稿落笔同轮，未提交）**：另一会话在工作树里铺了一档更大的改动
   （`git diff --stat`＝12 文件 +251/−51，另 4 个未跟踪新件），把「信任根」拆成**两档**：
   `config.h` 新增 `enum class SecurityLevel { Simple, High }`；`error.h` 三枚新码
   （`InsecureTransport`／`AuthFailed`／`PackageUntrusted`）；`http.h` 加 `AuthChallenge` 回调＋
   `compose_request_headers`＋TLS 前缀判定＋带请求头的 `get(url, headers)`；`events.h` 新增
   `UpdateEventKind::Cancelled`（＝electron 的 `update-cancelled`）；另新增 `pkg_sign.*`
   （OS 包签名核验）、`http.cpp`，以及 **`electron_compat.h`**——一层保留 camelCase 的 electron
   迁移别名（`setFeedURL`／`quitAndInstall`／`installPendingUpdateIfAvailable`）。Simple 档自陈口径
   ＝「HTTPS ＋包体摘要 ＋OS 签名，安全水位与 electron-updater 持平」。
   **本稿正文不改写**（它们描述 `01e8245` 的实况）；该笔一旦落地会覆写本稿五处：§1「清单可信／
   包可信／下发面」三行、§3 的 `update-cancelled` 行、§5「electron 强」第 1/2 条、§9.2 鉴权头缺口、
   §10「不接受裸清单体作真源」那条边界（Simple 档明确允许无签名清单体）。升档以该笔自身的落地账＋
   用例＋变异锚为准，勿据本稿或据未提交工作树断言其已存在。
   顺带记下两处**在途件内部自相矛盾**（本稿不代裁，留给该笔的作者会话）：
   ① `SecurityLevel` 注释写「Simple＝默认」，但同批 `UpdaterOptions` 字段实值仍是
   `security_level = SecurityLevel::High`——注释与代码不一致；
   ② 若真按注释把 Simple 定为默认，方向与本仓「新增开关默认走旧行为」的既有纪律相反
   （`01e8245` 的唯一行为就是 High＝签名信封），需单独裁定。
5. **锚点重算（本稿落笔后）**：首版按 `3e3bc6b` 记行号，期间主干前进三笔（`19a0bbf` 链 `version.lib`／
   `70f506a` 诊断串／`01e8245` WP-7 文档）⇒ 本稿 v2 侧锚点全部按 `01e8245` 重测（`error.h` 因注释增行
   实际未移位，`CMakeLists.txt` 的 smoke/release_chain_v2 分别后移到 `:1597`／`:570`），
   §9.6「文档面未收口」被 WP-7 覆写为「已收口，残项只剩 `catchup-release-chain.md:16`」。
   **判据沿用本仓纪律**：结论级「已收口/未收口」必须按现测 tip 复算，不能沿用落笔当时的祖先树。
6. **WP-9 已落地（dated 2026-12-07 本轮收口，覆写本稿的在途口径）**：第 4 条那档「未提交在途」现为两笔
   本地提交＝`14c9d8e`（能力面：双档／`headers`＋`AuthChallenge`／`update-cancelled`／`pkg_sign` 三平台／
   `electron_compat.h` 别名／三枚新错误码）＋`982cc05`（**只翻默认**＝`config.h:62` `SecurityLevel::Simple`）。
   ⇒ 第 4 条自记的两处矛盾均已消：① 注释与实值一致（默认就是 `Simple`，且用例
   `security_level_test.cpp:309-333` 把这条钉成非空断言）；② 「与既有纪律相反」由用户明示裁定解决
   ＝「默认必须是 Simple」，翻默认仍单独成笔（**「晚于实机验收」这一半只到本机面**：五态势
   88／110／112／99／123 ＋ ASan 22/22，CI 与三平台真机账仍开）。
   本稿被覆写的格子＝§1 的「清单可信／包可信／下发面」三行、§3 的 `update-cancelled` 行、
   §5「electron 强」第 1/2 条、§9.2 鉴权头缺口、§10「不接受裸清单体作真源」那条边界，
   以及 **§9.7 的四态势数（109/120/99/88 与 ASan 19/19 已作废＝按上面五态势＋ASan 22/22 读）**。
   另一处**本稿引用已失效**＝§9.6 的 `README.zh-cn.md:391/:553/:560`：WP-9 重排首页后 v2 单份清单在
   `:393/:399`、Simple 档边界在 `:553` 附近、5 分钟接入小节为 `:564`。**本稿仍未跟踪、是否入库待裁**；
   若入库，须先按本节把正文一次性对齐（不在本稿里同时留两套口径）。
7. **WP-10 已落地（dated 2026-12-07 · 本轮收口，覆写本稿两处口径＋第 6 条的本机数）**：客户端自本轮起
   **可直接吃 electron-builder 的 `latest.yml`**＝`make_electron_feed_source`（真源
   `updater/include/fns/updater/electron_feed.h` ＋ `updater/src/electron_feed.cpp`），它是接在既有
   `FeedSource` 缝上的适配层，`updater.cpp`／`manifest.cpp`／`download.cpp` **0 行改动**（`git diff
   --name-only` 可证）。⇒ 本稿两处被覆写：第 76 行「**客户端零 YAML 解析器**」失效（现为「客户端有一个
   只读 electron 子集的严格解析器」）；第 171 行「**不接受裸 `latest.yml` 作真源**」的裁定由用户
   「降维兼容」定调改为＝**Simple 档接受**（High 仍只认签名信封，登记过公钥的宿主收到无签名清单照样拒）。
   通道固有代价如实记：清单地址**无条件要求 HTTPS**（不看档位）、`release_seq` 由三段版本打包⇒
   **同号重发无法表达**、`stagingPercentage`／`blockmap` 不读、预发布版本拒读、`ElectronFeedOptions::product`
   必须与 `UpdaterOptions::product` 同值。第 6 条的本机数按本轮重测覆写＝五态势 **88／112／114／99／125**
   ＋ ASan 更新器子集 **24/24**（旧 88／110／112／99／123 ＋ 22/22 作废，原件仍在重建方案 §20）；
   七把变异锚与四条语义差台账＝`docs/updater-v2-rebuild-plan.md` §21。**真机面与 CI 定账照旧未收**，
   本稿也照旧**未跟踪、是否入库待裁**。

8. **入库轮的锚点重测与待裁清单（dated 2026-12-07 · 文档面收口轮，正文照旧不改写）**：
   - **`CMakeLists.txt` 侧（现测树＝main `d03e1fb` ＋ 在途 WP-11 工作树）**：本稿 §9.4 的四个锚全部前移，现测＝
     （**dated 二次复测**：本轮收笔前 WP-11 已由另一笔落库＝码 `3fd4b73` ＋ docs `24c1990`，下列每格对该
     HEAD 再 `grep -n` 复测过，值不变）
     `update_smoke` 门 `if(FENESTRA_ENABLE_UPDATER_BACK)` **:1638**、注册 **:1639-1640**、
     `fns_add_e2e_test(update_back update_smoke)` **:1732**、契约 `release_chain_v2` **:612**
     （原记 `:1597/:1596/:1690/:570` 属 `01e8245` 与更旧树；`:1690` 现落在 `fns_add_e2e_test` 宏体的
     `add_test(NAME e2e_${name} …)` 那一行，与「注册」不是同一处）。v2 模块门 **:380**、源列表尾
     `electron_feed.cpp` **:408**、v2 单测 24 项 **:428-578**、`fns-sign` 独立门 **:586-597**。逐格换算表：
     `code-wiki/08-updater.md` §11.5。
   - **代码锚抽样（只抽了本稿被引用最多的一批，其余未逐条重测＝待裁残项）**：仍命中＝
     `manifest.h:20`（`SignedEnvelope`）／`:55`（`kManifestFormat`）／`:95`（`select_artifact`）、
     `updater.h:20`（顺序注释）／`:36`／`:40`、`service.h:29`、`feed.h:15`、`feed.cpp:17`、
     `keyring.h:16`、`version.h:13`、`install.h:40`／`:52`、`events.h:22`、`apply.h:39`／`:64`／`:74`、
     `download.h` 的 `DownloadPolicy`；**已漂移**＝`config.h:23`→**`:47`**（`UpdaterOptions`，且
     `:13-15`／`:17`／`:31-33` 三组随 WP-9 的重排整体后移，`InstallPolicy` 现 `:24-28`）、
     `http.h:43`→**`:58`**（`get(url)`）与 `:62`（带请求头的重载）、`http.h:27`→**`:28`**
     （`StreamRequest`）、`manifest.h:60`→**`:62`**（`sha512_b64`）、`events.h:71`→**`:97`**
     （`subscribe`）、`state.h:56`→**`:58`**（`commit`）与 `:37`→**`:35`**（`ReplayVerdict`）、
     `download.h:35`→**`:47`**（`UpdateDownloader`）／`:50`→**`:64`**（`partial_path`；`DownloadResult::path` 现 `:40`）、
     `manifest.h:45`（`ManifestIdentity`）与 `:95` 仍命中。
     README 侧 §12.6 记的 `:393/:399/:553/:564` 现测＝**`:393`／`:399`／`:552`／`:565`**（两处差 1 行）。
   - **本稿正文与 `docs/api.md` §11 的口径冲突（列清单交裁定，本笔不自行改写结论）**：
     ① §1「包可信」行与 §5「electron 强」第 1 条说 v2 只有 sha512 复算、无 OS 包签名——api.md 现记 Simple 档
     已含 `WinVerifyTrust`／`SecStaticCode` 三条证据（`pkg_sign.h` 判定表）；② §1「下发面」行与 §5 第 2 条、
     §9.2 说清单侧**无请求头入口**——api.md 现记 `UpdaterOptions::headers`／`auth` ＋ `compose_request_headers`
     已实装且清单与取包同一套；③ §3 的 `update-cancelled` 行说 v2 **缺**该事件——api.md 现记 9 种 kind 含
     `update-cancelled`（且不计连续失败数）；④ §1「净差一句话」末句「最后一格正在被 §12.4 的在途改造补上」
     与 §12.4 整段的「未提交在途」定性——该批已以 `14c9d8e`／`982cc05` 落地（§12.6 已记，但 §1/§5/§9.2 正文未动）；
     ⑤ §4 末行「客户端零 YAML 解析器」——§12.7 已覆写，正文行未动。
     以上五条**是否合并进正文**（§12.6 自设的「入库前先对齐」条件）交裁定：本笔只入库＋加 dated 层，
     两套口径并存的状态**由本笔显式承认并留档**。
   - **本稿口径未动的部分照旧有效**：§2/§3 的 API 形态映射、§6 续传四类回退（`download.cpp` 侧本轮 0 改动）、
     §7「v2 默认档与 electron 最新形态同构」这条发现、§8 默认值取向、§10 「为什么故意不像 electron」、
     §11 未核项五条（仍未核）。
