# 自动更新模块对比：electron-updater × fns_updater v2

> **入库处置（dated 2026-12-07 · 文档面收口轮）**：本稿自本笔起**入库**（此前状态＝未跟踪、是否入库待裁）。
> 入库口径＝`docs/updater-v2-rebuild-plan.md` §21「仍开的面」原文所列三项**照旧开着**：第二阶②「傻瓜发布工具」未动、
> 本稿「README 已宣称吃 electron 链」的口径自 WP-10 起才是字面真话、**WP-8 下游迁移与 v2 的 CI 定账不变**。
> 本笔只补文首处置说明与 §12.8 的 dated 锚点重测，**正文与 §12 各条一律不改写**（含 §12.6 那句「若入库须先按本节把
> 正文一次性对齐」——该条件本轮**未执行**，理由与待裁清单见 §12.8 末段）。

> **对齐处置（dated 2026-12-07 · 线 A 裁定轮，本笔）**：§12.8 末段那条待裁项已裁定＝**补做对齐**。理由＝文首所述
> 入库条件是本稿自设的，而该稿已随 `4ab6b16` 入库；§1 这类「一屏结论」表会被当作**现况**读，留着「v2 只有 sha512
> 复算／清单侧无请求头」这种对自家代码的失实断言，比留着旧措辞代价更大。
> 本笔只改**被 WP-9／WP-10 覆写的结论格**（§1 四行＋净差句、§2 一处锚、§3 取消事件行、§4 两行、§5 两条、
> §7／§8 的 `config.h` 锚、§9.2／§9.4／§9.6／§9.7、§10 一条边界），每格在原位标 `（原口径见 §12.9）`；
> **§12.1–§12.8 一字不删**＝原口径、在途登记、撤回记录全部留在台账里。
> **行号口径自此分两面**：本笔改写过的格子按现测树 **`4ab6b16`**（WP-11 之后的文档面顶端）逐格 `grep -n` 复核，
> 结果与替换前原文一并列在 §12.9；未被本笔触及的格子仍按文首声明的 `01e8245` 读（其漂移由 §12.8 登记，未在本笔重测）。
>
> **dated 2026-12-07（主线定账轮）· 行号口径再加一面**：上句的 `4ab6b16` 之后，`CMakeLists.txt` 与 `feed.h`
> 又被两笔代码改动推移过——WP-12（`ce63e02`）在 `CMakeLists.txt` 插 9 行（规则＝**≤408 不变／409–578 +2／≥579 +9**，
> 总行 2020→2029），线 A（`aaa1f12`）给 `feed.h` 加 `#include <vector>` 后**同文件内位移不统一**
> （`class FeedSource` 15→16、`make_http_feed_source` 23-24→28-31、`make_static_feed_source` 27→34）。
> 凡本稿引用的 `CMakeLists.txt:409` 及其后行号、以及上述 `feed.h` 三格，按这两条换算；
> 权威逐格表＝`docs/updater-v2-rebuild-plan.md` §24／§24.1，并已收进同文件 **§27**＝四张面＋逐格真值（原
> `/tmp/fns-cmake-shift-20261207.md` 随授权清扫轮消失，不再作为引用目标）。
> **dated 2026-12-07 晚（主线）· 面三**：上句「总行 2020→2029」之后，`CMakeLists.txt` 又被 #33 的 `795d0c5` 净 +3
> （原 `:2001` 的 `set(CPACK_PACKAGE_VERSION "0.1.0")` 改成 4 行）⇒ 规则＝≤2000 不变／≥2002 各 +3，**现测总行 2032**
> （`b1f25a7`／`384479e`／`ad94641` 对该文件 0 变化）。线 B 报的 2029＝WP-12 后、#33 前的正确现值；早前出现的
> 2031 系量法误差＝`C=$(git show rev:path)` 会吞掉末尾空行，树行数须 `git show rev:path | wc -l`。
> **五态势计数已随之改**：24 项 v2 单测 → **25 项**；`ctest -N` 五档实测 **88／113／115／99／126**（§24.1）。


> 状态：**对比稿（2026-12-07 盘上实测，含 §12 勘误与锚点重算）**。本稿不做实现动作；v2 的残项队列以
> `docs/updater-v2-rebuild-plan.md` §17 为准，本稿只回答「与 electron-updater 差在哪儿、差得有道理吗」。
> 对比对象＝**重建中的 v2**（`updater/`，门 `FENESTRA_ENABLE_UPDATER` 默认 OFF，WP-0～WP-7 已落但
> **未推／未 tag／远端 CI 账未收**），与旧档 `updater-back/`（v1）无关。
> **dated 2026-12-07 晚（主线）· 上句状态部分作废**：WP-0～WP-12 及同期 docs 已随链双侧上主干（现测 HEAD `ad94641`，
> github／origin 同值），且 `bcb3418` 三面账已 per-job 收口＝CI 7/7＋Release 四腿 success 且步级 `publish=completed/skipped`
> ＋docs success，两侧指向该 sha 的 tag＝0/0（`scripts/check_release_meta.py` 本地同判）。**「未 tag」仍成立**＝发布/tagging
> 全程等明示词；0.3.1-beta 演练 run `47847706868` 停在 publish step5 的 **Gate 0**（`vars.FNS_PUBLISH_APPROVE` 未设＝拦），
> step6–17 全 skipped＝远端零写，五处判据已回读。原句保留以存当时口径。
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
| 清单可信 | 裸 YAML，元数据**无 detached signature**；靠 TLS ＋仓库权限 | **两档**：默认 `Simple` 接受裸清单体，显式 `High` 才要求 **Ed25519 签名信封**＋`key_id`＋用途隔离（`updater/include/fns/updater/manifest.h:20`、`config.h:41-44` 与默认档 `:64`）。两档共有、且不降级的硬规则＝**带签名必先验签**，Simple 只多接受「完全不带签名」这一种形态（`config.h:39-40`；原口径见 §12.9） |
| 回滚防护 | 只挡版本序（`allowDowngrade=false`） | 版本序**＋**`release_seq` 单调游标，回退＝`ReplayDetected`（`updater/include/fns/updater/state.h:58` 的 `commit` 拒绝游标回退） |
| 包可信 | **OS 级签名校验**（Windows Authenticode／macOS Squirrel） | **Simple 档同样过操作系统签名核验**＝Windows `WinVerifyTrust`／macOS `SecStaticCode`（`updater/include/fns/updater/pkg_sign.h:18` 判定表＋`:59` 入口，证据三条见 `config.h:34-38`）；`.zip`／`.tar.gz`／`.AppImage`／`.dmg` 等非代码对象判 `Unsupported` 放行＝**与 electron 同水位而非更严**；`High` 档沿用清单摘要复算（`updater/include/fns/updater/install.h:40`）（原口径见 §12.9） |
| 传输省量 | blockmap 字节差量（默认开） | 无差量；**断点续传四类回退**（默认开） |
| 下发面 | 6 家 provider ＋鉴权头＋跨跳头策略 | `FeedSource` 抽象＋HTTP 一种实现，**带请求头**＝静态头 `config.h:66` ＋ 逐次回调 `:68`，由 `compose_request_headers`（`updater/include/fns/updater/http.h:50-51`）统一组装；无 provider 生态（§10）（原口径见 §12.9） |
| 灰度 | `stagingPercentage`（按用户 ID 数值比对） | 无此格（吃 electron 清单时该字段被忽略＝渐进发布在 fns 侧不生效，`docs/api.md` §11） |
| 验证账 | 生态级久经使用 | 本机五态势（全新 binaryDir，`ctest -N`）**88／112／114／99／125**＋ASan 更新器子集 **24/24**；变异锚按 WP 分批有名（重建方案 §20 六把／§21 七把／§22 七把）；**CI 与三平台真机账未收**（原口径见 §12.9） |

**净差一句话**：electron 赢在分发便利与生态（provider、差量、灰度、通知、开箱自动装），v2 赢在
**清单这一格可选的可验证性**（`High` 档的签名＋序号＋用途隔离，且顺序纪律有变异锚钉住）。
「v2 缺安装包 OS 签名校验」这一格**已不再成立**＝WP-9 的 `pkg_sign` 把 Simple 档拉到与 electron 同一水位
（§5.1、§12.6）；剩下的差额是**单向的**：electron 没有「元数据签名」这个格子，v2 没有 provider 生态／
字节差量／灰度／内建通知（§9、§10）（原口径见 §12.9）。

## 2. API 形态

| 语义 | electron（源码位点） | v2（头文件位点） |
| --- | --- | --- |
| 配置注入 | 单例上的可变属性：`autoDownload`／`allowDowngrade`／`autoInstallEvent`（`AppUpdater.ts:168/193/293`） | 构造期聚合：`updater/include/fns/updater/config.h:47` `UpdaterOptions`（原锚 `:23` 已漂移，WP-9 加了 `SecurityLevel` 注释块）；调度参数另在 `updater/include/fns/updater/service.h:29` `ServiceOptions` |
| 检查 | `checkForUpdates()` → Promise | `updater/include/fns/updater/updater.h:36` `check_for_updates()` → `expected<optional<UpdateInfo>, UpdateError>`；`nullopt`＝无更新，**错误不返回部分结果** |
| 一站式带通知 | `checkForUpdatesAndNotify(downloadNotification?)`（`AppUpdater.ts:806`） | **无对应物**（框架不内建通知与系统对话框） |
| 下载 | `downloadUpdate()` → Promise<boolean>（异步、可取消） | `updater/include/fns/updater/updater.h:40` `download_update()`＝**同步**＋`std::stop_token`；下载器本体 `updater/include/fns/updater/download.h:47`（原锚 `:35`） |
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
| `download-progress` | `download-progress` | v2 载荷只有 `received`/`total`（`updater/include/fns/updater/events.h:65-66`，原锚 `:56-58`）；electron 是 `ProgressInfo`（含百分比与速率，字段名见 §11.3） |
| `update-downloaded` | `downloaded` | v2 钉「末次进度上报与 `downloaded` 都只在校验通过之后」（`updater/include/fns/updater/download.h:24` 的终态语义注释；原锚 `:25`／`:22-24`） |
| `update-cancelled` | `update-cancelled`＝`UpdateEventKind::Cancelled`（`updater/include/fns/updater/events.h:30`） | WP-9 已补（原记「缺」＝§12.9）。错误码 `UpdateError::Cancelled`（`updater/include/fns/updater/error.h:34`）与事件格并存。**方向差异**＝v2 明确把「取消」与「失败」分开：`Cancelled` 与 `Error` 互斥、游标与待装标记都不动、**不计入连续失败数**（`events.h:61`，`docs/api.md` §11 事件流段）＝宿主不会因一次中止被推高退避 |
| `login` | **无此格** | v2 不走「发事件等宿主补凭据」的姿势，改由配置期回调承担＝`AuthChallenge`（`updater/include/fns/updater/config.h:68`、`http.h:41`）：请求发出前同步问一次，返回 `false`＝`AuthFailed` 且**连接不发**（`error.h:40`）。原记「无交互式鉴权缝」仍成立＝没有会话式重登，但鉴权入口本身已有（§12.9） |
| — | `applying`／`applied` | electron 无此两格；v2 因 `DeferredAtStartup` 需要「补装发生了什么」的可观测量 |

## 4. feed 与清单格式

| 点 | electron | v2 |
| --- | --- | --- |
| 取几个文件 | `getChannelFilename` ＝ `` `${channel}.yml` ``（`util.ts:34`），Generic provider 只取该渠道文件；平台后缀规则见 §11.2 | **单份** `manifest-feed.json` 覆盖三平台×多形态，渠道内嵌在 payload 里 |
| 外层结构 | 裸 YAML/JSON，无签名层 | **按档位分**：`High` 只认 `{"payload","signature","key_id?"}`（`updater/include/fns/updater/manifest.h:20`），验签**只对 payload 原始字节**（`updater/include/fns/updater/keyring.h:57`）；`Simple` 额外接受「外层连签名都没有」的裸清单体，代价是作者性证据改由 HTTPS＋摘要＋包体签名三条共同提供（`config.h:34-38`；`updater/src/updater.cpp:60-67`）。两档共有的规则＝带签名而验不过绝不降级放行（`updater.cpp:78-95`） |
| 摘要 | `sha512`（base64）＋ `blockMapSize` | 同形 `sha512_b64`（`updater/include/fns/updater/manifest.h:62`，原锚 `:60`）；无 blockmap 格 |
| 多产物 | `files[]`（url/sha512/size） | `files[]`（url/sha512/size/**platform/arch**）——平台/架构进清单，由宿主显式给探测值（`updater/include/fns/updater/download.h:55-58`，原锚 `:43`） |
| 选择规则 | provider/updater 各自匹配 target | `updater/include/fns/updater/manifest.h:95` `select_artifact` 取**第一个**匹配项＝顺序契约；发布链按「同平台可安装形态在前」定序（`scripts/gen_release_manifest.py:14`） |
| 身份/谱系 | 无「认领」概念 | `schema==2` ＋ `format=="fns-v2"` 才认领（`updater/include/fns/updater/manifest.h:55`，身份判定 `:45`）；v1 清单＝`UnsupportedSchema`，绝不按 v2 语义解释 |
| 版本语义 | semver 全套（预发布、`allowPrerelease`） | **恰好三段纯数字**，不 trim、不带 `v`、无预发布位（`updater/include/fns/updater/version.h:13`） |
| 灰度 | `stagingPercentage`（`AppUpdater.ts:843`，默认逻辑见 :666） | 无 |
| 迁移入口 | — | **两侧都有入口**：发布链 `gen_release_manifest.py --from-latest-yml` 读现成 electron feed；客户端自 WP-10 起可**直接吃 `latest.yml`**＝`make_electron_feed_source`（`updater/include/fns/updater/electron_feed.h`＋`updater/src/electron_feed.cpp:320-333`），是接在既有 `FeedSource` 缝上的适配层，`updater.cpp`／`manifest.cpp`／`download.cpp` 0 行改动。原记「客户端零 YAML 解析器」已失效＝现况是「**一个只读 electron 子集的严格解析器**」（19 格非法形态逐个 `InvalidManifest`，见 §12.7 与 `docs/updater-v2-rebuild-plan.md` §21） |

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

**electron 侧仍需注意的差（WP-9 对齐后重述，原两条结论见 §12.9）**：

1. **OS 包签名那一格已同轨，覆盖面不同**：electron 在 Windows 侧有 `windowsExecutableCodeSignatureVerifier.ts`
   并对 pending NSIS 包做 Authenticode 复核（`types.ts:201`），macOS 走 Squirrel/ShipIt 的签名链。v2 的 Simple 档
   现在也在成品落地后、进度终态发出前过 `verify_package_trust()`（`updater/include/fns/updater/pkg_sign.h:59-66`，
   判定表 `:18`；不过＝删成品按 `PackageUntrusted` 返回，`error.h:41`）。**残余差在两处**：① 归档类形态
   （`.zip`／`.tar.gz`／`.AppImage`／`.dmg`）本身不是代码对象，判 `Unsupported` **放行**＝Simple 对这几格实际是
   「TLS＋摘要」，与 electron 同水位而非更严（`docs/api.md` §11「Simple 档的证据与已知边界」）；② macOS 的
   公证（notarization）链 v2 不复算，只看签名状态（`SecStaticCode` 层）。
2. **携带凭据这一格已补，但姿势不同**：electron 是 `headers` ＋ `crossOriginHeaders` 逐跳决定带哪些头
   （`types.ts:11-18`）；v2 是**静态头 ＋ 同步回调**（`config.h:66`／`:68` → `compose_request_headers`，
   `http.h:50-51`），清单 GET 与产物下载／续传走同一次组装（`updater/src/updater.cpp:64-67`、
   `updater/src/download.cpp:217`、`updater/src/electron_feed.cpp:324`），回调返回 `false`＝`AuthFailed` 且请求不发。
   差异＝v2 没有「按 host 自动剥离凭据」的内置逐跳策略，要做只能在回调里按 URL 自己判（`README.zh-cn.md:718` 的口径）。
   **本笔新测得一条边界（未修，登记在 §12.9）**：这套组装只覆盖**内置**取数路径；宿主若注入自定义
   `FeedSource`——含公开的 `make_http_feed_source`（`updater/src/feed.cpp:18` 调的是**不带请求头**的
   `get(url)`，`http.h:58`）——清单侧的 `headers`／`auth` 与 Simple 的 HTTPS 门**都不生效**（该文件本轮 0 改动，
   注入源的传输由宿主自负）。
3. **装失败不硬退**：`cancelQuitOnInstallFailure` 在装不上时取消那次「等安装的退出」并补发 `error`
   （`BaseUpdater.ts:455`）——v2 对应物是 `install_pending_at_startup` 失败保留标记，但**不会**拦住宿主已经走到的退出流程。

**结论**：不是谁全面占优，且「谁更严」按档位分开说才成立（原句只对了 `High`，见 §12.9）。
v2 的 `High` 档把作者性押在**清单可验证**上——清单被替换必然炸在验签或序号上，而 electron 下只需拿到 CDN
或仓库写权限；v2 的默认 `Simple` 档则与 electron **同轨**——作者性来自 TLS＋摘要＋包体 OS 签名三条，
比 electron 多的只有一格＝序号防重放（`release_seq`，electron 无对应格），少的则是归档类包体的包签名证据
（判 `Unsupported` 放行）。两档共享的顺序纪律与游标键隔离不因档位而放松（§5 前段 1–3 条）。

## 6. 下载与续传

| 点 | electron | v2 |
| --- | --- | --- |
| 省量手段 | blockmap／bsdiff 字节差量，`disableDifferentialDownload` 默认 false（`AppUpdater.ts:377`）＝**默认开** | 无差量（§1 边界）；省量来自续传 |
| 半截件 | pending 缓存目录 `pending/` ＋ `update-info.json`（`DownloadedUpdateHelper.ts:112/413`），再校验时按新元数据的 checksum 复核（:226） | `<目标摘要前缀>.partial`（`updater/include/fns/updater/download.h:64`，原锚 `:50`）——**按摘要键控**，跨版本拼接无法发生 |
| 续传回退 | 差量失败回全量 ⚠️（细节未逐字读） | 四类全有用例＋变异锚：①服务端忽略 `Range` 回 200 → 就地转全量（`updater/src/download.cpp:229`）；②`206` 回显 `start`≠盘上偏移或 `total`≠清单 `size` → 本段作废（`:247`）；③`416` 且盘长≠声明 → 删前缀重下（`:298`）；④**校验类**失败必删 partial（`:311` 体积／`:330` 摘要，删除点 `:312`／`:323`）。只有传输类失败与取消保留（原锚 `:208/:233/:277/:290/:302` 属更早树） |
| 重试上界 | 内部重试 ⚠️ 未核次数语义 | `kMaxAttempts = 2` 有硬断言（`updater/src/download.cpp:24`，原锚 `:23`；`download_verify` 用例钉「一轮续传＋一轮全量」） |
| 缓存清理 | 装完/换代时清 pending 目录（`DownloadedUpdateHelper.ts:313/331`） | **无 TTL/LRU 清扫**＝残项（§9.3） |

## 7. 安装落点与退出时机

| 档 | electron | v2 | 平台可承诺范围 |
| --- | --- | --- | --- |
| 退出不装，下次启动补装 | `autoInstallEvent = "onNextLaunch"` ＋ `quitAndInstall({ waitUntilNextLaunch: true })` 同族（`AppUpdater.ts:241-247`） | **`DeferredAtStartup`＝默认**（`updater/include/fns/updater/config.h:25` 枚举、`:57` 实值；原锚 `:17`） | 三平台都可 |
| 退出前装完再退出 | 默认 `"onQuit"`（`AppUpdater.ts:193`） | `ImmediateOnQuit`（可选） | macOS／Windows 可；**Linux 不可承诺**（会话结束／SIGTERM 只收得到最终通知） |
| 装完直接重启 | `"onQuit"` ＋ `autoRunAppAfterInstall = true`（`:268`） ⚠️ 组合语义未逐字核 | `RelaunchNow`（可选，需宿主先让出单实例锁，`updater/include/fns/updater/apply.h:80`） | 三平台都可，但须宿主配合 |
| 只下不装 | `"manual"`（`AppUpdater.ts:188`） | 策略为空的服务实例＝只查只下，`quit_and_install` 报 `ApplyUnsupported`（`updater/include/fns/updater/service.h:54`） | — |

**值得记的发现**：v2 选 `DeferredAtStartup` 为默认的理由是「Linux 退出路径来不及装」（`updater/include/fns/updater/config.h:16-18` 与
`docs/updater-v2-rebuild-plan.md` §11.1），而 electron 在 v7 里新增的 `"onNextLaunch"` ＋ 启动期
`installPendingUpdateIfAvailable()` 是同一姿势。也就是说，本模块「与 electron 不同」的默认档，如今是
**与 electron 最新形态同构**，只比它早了三档平台硬约束的显式声明。

## 8. 默认值对照（最能说明取向的一栏）

| 开关 | electron 默认 | v2 默认 | 证据 |
| --- | --- | --- | --- |
| 自动下载 | `true` | `false` | `AppUpdater.ts:168` ／ `updater/include/fns/updater/config.h:58`（原锚 `:32`） |
| 轮询 | 由宿主自己 `checkForUpdates()`，但装/下全自动 | `poll_interval = 0`＝不轮询，`start()` 不起线程 | `updater/include/fns/updater/config.h:59` ＋ `updater/include/fns/updater/service.h:75` |
| 退出时安装 | `"onQuit"` | `DeferredAtStartup` | `AppUpdater.ts:193` ／ `updater/include/fns/updater/config.h:57`（原锚 `:31`） |
| 信任档位 | 无档位概念（裸清单＋TLS＋包签名） | `security_level = Simple`＝**默认零凭据**；`High` 才要求清单签名 | `updater/include/fns/updater/config.h:64`（枚举与口径注释 `:41-44`） |
| 降级 | `allowDowngrade = false` | 版本低于当前＝`DowngradeRejected`，**且**序号回退＝`ReplayDetected` | `AppUpdater.ts:293` ／ `updater/include/fns/updater/error.h:22-23`（原锚 `:21-22`） |
| 字节差量 | 开 | 无此功能 | `AppUpdater.ts:377` |
| 重复错误上报 | ⚠️ 未核 | `suppress_repeat_errors = true`（同错误码只发一次） | `updater/include/fns/updater/service.h:37` |
| 失败退避 | ⚠️ 未核 | `retry_backoff_base=60s`、`max_backoff=3600s`、抖动 `[0, 退避/8]` 且**纯函数** | `updater/include/fns/updater/service.h:31-35` |

v2 首轮把高副作用行为一律关掉的依据不是保守审美，是仓内既有纪律：**发布链/后台行为开关默认走旧（静默）行为，
翻默认必另笔且晚于真机账**（`docs/updater-v2-rebuild-plan.md` §11.1 Q2）。真机跑通后要翻，也只翻代码默认，
不改本表的「未验证」起账口径。

## 9. v2 当前明确缺口（照 `01e8245` 代码实况，非照设计稿）

1. **无异步下载面**：v1 的 `AsyncDownload`／`download_async`（`updater-back/include/fns/updater_back/updater.h:61/97`）
   在 v2 **不存在**；`download()` 与 `tick()` 都是同步。mote 迁移会直接撞这一格（下游映射表进 WP-8）。
   - dated 处置（2026-12-07 · WP-12 异步取包面落地轮，本笔）：**上面这格已补上**＝`async.h`／`async.cpp` 提供
     `download_update_async(updater, info, options)` ＋ move-only 句柄 `AsyncDownload`（`valid` / `done` / `cancel` / 可重复 `get`）。
     形态＝**薄封装**：线程＋`std::stop_source` 转发＋终态交付，取包走的仍是 `AutoUpdater::downloader()` 上那同一个
     `UpdateDownloader::download`——`download.cpp`／`updater.cpp` 现测 **0 行改动**（只有既有声明头补了不动语义的跨引用注释），
     信任顺序／游标推进点／默认档一格未动。**四条语义硬闸各有用例钉住**：取消只出 `update-cancelled` 且不发 `error`、
     异步与同参同步逐格同值、句柄与 `AutoUpdater` 析构不悬挂（句柄析构＝`request_stop`＋`join`）、接 bus 时终态事件先于
     结果置位再于完成回调；跨平台取证脚本＝`updater/tests/async_download_test.cpp`（ctest 用例 `async_download`）。
     **名字与形状仍与 v1 不同**（`AsyncDownload::task`＋`task.wait()`＋`DownloadOptions` ↔ v2 `AsyncDownloadOptions`），迁移改的是
     调用点不是语义＝WP-8 的 mote 下游映射表里"缺异步"那一行（③ 类断链）不再需要先补缝，按名映射即可。
     台账（含计数、ASan、三把变异锚与边界）在 `docs/updater-v2-rebuild-plan.md` §24；证据为 macOS 本机面，Windows／Debian
     真机与 CI 面本轮**未跑**（本笔禁区＝不推送／不 dispatch／不发版）＝交入库轮。
2. **清单侧有请求头，但只覆盖内置取数路径**：`UpdaterOptions::headers`／`auth`（`config.h:66`／`:68`）经
   `compose_request_headers`（`http.h:50-51`）同时作用于清单 GET（`updater.cpp:64-67`）、electron 源
   （`electron_feed.cpp:324`）与产物下载／续传（`download.cpp:217`）⇒ 原「私有仓库走不通」这条已不成立（§12.9）。
   **残余缺口换了位置**＝宿主若注入自定义 `FeedSource`（含公开的 `make_http_feed_source`），
   它调的是不带请求头的 `get(url)`（`feed.cpp:18`／`http.h:58`），配置里的头与 Simple 的 HTTPS 门都在该路径外生效与否
   由宿主自定；这条边界已在 §12.9 登记为**待裁残项**（本笔只记不修）。
   - dated 处置（2026-12-07 · 线 A 落地轮，本笔）：**上面这条的凭据半边已修掉**＝`make_http_feed_source` 现接受可选
     静态头与 `AuthChallenge`（`feed.h:28-31`），给了凭据便在源内走同一次 `compose_request_headers`（`feed.cpp:41`）
     并命中带请求头的 `get(url, headers)`（`feed.cpp:44`／`http.h:62`），回调否决＝`AuthFailed` 且请求根本不发起
     （`feed.cpp:42`）；**不给凭据＝逐字旧行为**，仍调无头 `get(url)`（`feed.cpp:38`）＝默认档行为面一字未动。
     **残余只剩档位那半，且是按裁定保留**：Simple 的清单 HTTPS 前缀门仍只在内置路径上判（`updater.cpp:60`），
     注入任何源（含 `make_http_feed_source`）都不经那道门＝不把 `SecurityLevel` 语义搬进源里，宿主自写源时自负传输层。
     原文不删；本行的 `feed.cpp:18` 是**改动前**位置，现测该 `client_->get(feed_url_)` 在 **`:38`**。
3. **partial 无 TTL/LRU 清扫**：只在失败路径删自己那一份（`updater/src/download.cpp` 的 `remove_quietly`
   八个调用点 `:156/:180/:196/:284/:289/:299/:312/:323`，本笔现测；原记「六处」），全模块 `ttl`／`lru`／`prune` 0 命中，
   跨版本残留会长期堆积。
4. **无 v2 侧 e2e**：`update_smoke` 仍链 `fns_updater_back`（`CMakeLists.txt:1648-1649`，门在 `:1647`，
   e2e 注册 `fns_add_e2e_test(update_back update_smoke)` 在 `:1741`；原锚 `:1597/:1596/:1690` 属 `01e8245` 树。
   **本格 dated 2026-12-07 按 `ce63e02` 重算＝该线之后整体 +9**，换算表见 `docs/updater-v2-rebuild-plan.md` §24）；
   v2 最接近端到端的是 `release_chain_v2` 契约探针（`CMakeLists.txt:621`）与 **25 项** v2 单测
   （`add_test` 区间 `:430-580`，WP-12 新增的 `async_download` 登记在 `:587`）。
5. **能力矩阵归零**：v1 攒的 mdpad 真机 0.1.0→0.2.0 PASS **不能移接到 v2 名下**；三平台退出安装真机各一条未跑。
6. **文档面已收口**：`README.zh-cn.md:393`／`:399` 写 v2 单份清单、`:539` 起「自动更新（可选模块）」章、
   `:552-556` Simple 档三处已知收窄、`:565` 起「5 分钟接入（Simple 档，默认）」、`:648` `files[]` 保持数组
   （以上为现测 `4ab6b16` 树，本笔逐格 `grep -n` 复算）。旧句「不包含自动轮询」在活文档面 0 命中（仅存于 v1 冻结原件
   `updater-back/include/fns/updater_back/updater.h:76`，属历史正文不改写）。
   **残项只剩一处**：`docs/catchup-release-chain.md:16` 仍写 `manifest-<platform>.json` 旧形态（本笔现测仍在＝待裁，见 §12.9）。
7. **远端账未收**：本机五态势（三门全关 **88**／仅 v2 **112**／v2+SIGN **114**／仅 BACK **99**／三档全开 **125**，
   全新 binaryDir＋`ctest -N`）＋ ASan 更新器子集 **24/24** 不代称 CI 绿——无推送授权，
   `docs/updater-v2-rebuild-plan.md` §21／§22 明记此点（原记四态势 109/120/99/88＋ASan 19/19 已作废＝§12.6、§12.7）。

## 10. 为什么故意不像 electron

- **不做 provider 生态**：只留 `FeedSource` 可插拔缝（`updater/include/fns/updater/feed.h:15`），不内置 GitHub/GitLab/Bitbucket/Keygen。
  首轮真源只有一个自家 URL；provider 多一个就多一条「清单从哪来」的信任路径。
- **不做 blockmap**：包体几百 KB～几 MB，省带宽≈0，换来全模块最大的一处解码器攻击面。
  重开条件＝某狗粮应用交付包实测 ≥ 50 MB，或带宽受限下发成为一等需求。
- **`latest.yml` 的边界（本笔按 WP-9／WP-10 现况改写，原口径见 §12.9）**：**Simple 档接受** electron 的
  `latest.yml` 作真源，且客户端直接读它（§4 末行）；**High 档照旧只认签名信封**，登记过公钥的宿主收到无签名清单
  仍拒＝`InvalidEnvelope`／`KeyNotFound`，适配器不是绕过签名档的降级后门（`docs/api.md` §11 四条边界、
  重建方案 §21）。这条边界从「不接受」改为「按档位接受」由用户「降维兼容」定调明示裁定，不是本稿的推断。
  仍成立的一条＝**这不是「直连第三方 electron CDN」**：读谁的 `latest.yml` 由宿主自己填 `feed_url`，
  且清单通道无条件要求 HTTPS（`electron_feed.cpp:320`，不看档位）。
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
   `electron_compat.h` 别名／三枚新错误码）＋`982cc05`（**只翻默认**＝`config.h:64` `SecurityLevel::Simple`）。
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
9. **正文对齐执行记录（dated 2026-12-07 · 线 A 裁定轮，本笔）**：裁定＝**补做** §12.6 自设的「入库前先对齐」条件。
   判据不是体例偏好，是这本册子的读者画像——§1 那张「一屏结论」会被当成现况引用（首页、issue、跨仓迁移表都引它），
   而其中三格在 `14c9d8e`／`982cc05`／`84ff572` 之后已是对自家代码的**失实断言**，不是历史。历史留在 §12：
   §12.1–§12.8 **一字未删**，本笔只在被改的格子加 `（原口径见 §12.9）` 指针。

   逐格处置（现测树＝**`4ab6b16`**，即 WP-11 之后的文档面顶端；每格本笔自行 `grep -n`／`sed` 复核，未沿用 §12.8 的数）：

   | 格子 | 原口径 | 现口径 | 本笔现测锚 |
   | --- | --- | --- | --- |
   | §1 清单可信 | 只有 Ed25519 签名信封 | 两档；默认 `Simple` 接受裸清单体，`High` 才要信封 | `manifest.h:20`、`config.h:41-44`／`:64`／`:39-40`、`updater.cpp:78-95` |
   | §1 包可信 | 只有 `sha512` 复算 | Simple 过 `WinVerifyTrust`／`SecStaticCode`；归档类 `Unsupported` 放行＝同水位 | `pkg_sign.h:18`／`:59-66`、`config.h:34-38`、`error.h:41`、`install.h:40`（High 沿用） |
   | §1 下发面 | **无请求头入口** | 静态头＋逐次回调，清单与取包同一次组装 | `config.h:66`／`:68`、`http.h:50-51`、`updater.cpp:64-67`、`download.cpp:217`、`electron_feed.cpp:324` |
   | §1 验证账 | 120/120＋ASan 19/19＋13 把变异锚 | 五态势 88／112／114／99／125＋ASan 24/24；变异锚 §20 六／§21 七／§22 七 | 重建方案 §21 末段（`:689-691` 的五态命名）、§22「门禁与回归账」 |
   | §1 净差句末 | 「v2 缺包 OS 签名＝在途」 | 该格已对齐，差额变为单向 | 同上＋§5.1 |
   | §2 配置注入 | `config.h:23` | `:47` | `grep -n 'struct UpdaterOptions' config.h` → 47 |
   | §2 下载器本体 | `download.h:35` | `:47` | `grep -n 'class UpdateDownloader'` → 47 |
   | §3 `update-cancelled` | **缺** | 有＝`UpdateEventKind::Cancelled` | `events.h:22`（枚举）／`:30`（格）／`:61`（与 Error 互斥、不动游标）、`error.h:34` |
   | §3 `login` | 缺（无鉴权缝） | 无事件格，改由配置期回调 | `config.h:68`、`http.h:41`、`error.h:40` |
   | §3 载荷／终态 | `events.h:56-58`／`download.h:25`、`:22-24` | `events.h:65-66`／`download.h:24` | 同左 |
   | §4 外层结构／摘要／多产物 | 单档口径；`:60`；`:43` | 按档位分；`:62`；`:55-58` | `manifest.h:62`、`download.h:55-58`、`keyring.h:57`（原 `:56-57`） |
   | §4 迁移入口 | 客户端零 YAML 解析器 | 有一个只读 electron 子集的严格解析器 | `electron_feed.h`＋`electron_feed.cpp:320-333`、重建方案 §21（19 格非法形态） |
   | §5 electron 强 1／2 | OS 包签名／携带凭据＝v2 缺 | 两格已同轨，差额改写为「覆盖面」与「姿势」 | 同上＋§9.2 |
   | §5 结论 | 「v2 元数据可验证优先」 | 按档位分开说才成立 | `config.h:30-40` |
   | §6 续传四类／重试上界／partial 键 | `:208/:233/:277/:290/:302`、`:23`、`download.h:50` | `:229/:247/:298/:311(＋312)/:330(＋323)`、`:24`、`:64` | `grep -n '裁决 B①..④\|kMaxAttempts' download.cpp` → 229／247／298／311／24 |
   | §7／§8 默认档锚 | `config.h:17`／`:31-33`／`:13-15`；`error.h:21-22` | `:25`＋`:57`／`:57-59`／`:16-18`；`:22-23` | 并新增一行「信任档位默认＝`Simple`」＝`config.h:64` |
   | §9.2／§9.3／§9.4／§9.6／§9.7 | 无头／六处／旧 CMake 锚／旧 README 锚／四态势 | 见正文各行 | `feed.cpp:18`、`remove_quietly` 八个调用点、`CMakeLists.txt:1638/:1639-1640/:1732/:612/:428-578`、`README.zh-cn.md:393/:399/:539/:552-556/:565/:648` |
   | §10 `latest.yml` 那条 | 不接受作真源 | 按档位接受（用户裁定，非本稿推断） | `electron_feed.cpp:320`（恒 HTTPS，不看档位）、`docs/api.md` §11 四条边界 |

   **对 §12.8 两处重测数的订正（本笔现测）**：① `feed.cpp:17` 并非「仍命中」＝`client_->get(feed_url_)` 现第 **18** 行；
   ② `state.h:37` 未漂移＝该行仍是 `AlreadySeen`（幂等放行），`:35` 是 `ReplayVerdict` 枚举本身——两个数都对，
   只是 §12.8 把它们当成同一格。其余 §12.8 列的漂移值（`config.h:47`／`http.h:58`／`:62`／`:28`／`manifest.h:62`／
   `events.h:97`／`state.h:58`／`download.h:47`／`:64`／`:40`／`apply.h:39/:64/:74`／README `:393/:399/:552/:565`／
   CMake `:380/:408/:428-578/:586-597/:612/:1638/:1732`）本笔**逐格复核后全部成立**。

   **本笔新测得的一条边界（只记不修，交裁）**：Simple 档的两条清单门（HTTPS 前缀、鉴权否决）与 `headers`／`auth`
   只覆盖**内置**取数路径；宿主注入 `FeedSource`（含公开的 `make_http_feed_source`，其 `fetch()` 走不带请求头的
   `get(url)`）时由注入方自负。已如实写进 `docs/api.md:600` 与 `docs/en/api.md:1404`（原 :599 那句「清单与取包
   同一套」现加了「只对内置路径成立」的限定）。**待裁选项**＝是否让 `make_http_feed_source` 在构造期接一份
   请求头（＝把内置路径的门搬进源里），或反过来把它降为「仅供用例」的内部件、公开面只留带配置的入口。
   两者都要新增用例＋变异锚，属独立一笔，不在本对齐笔里动代码。

   **dated 处置（2026-12-07 · 线 A 落地轮，本笔）**：上面「待裁选项」裁定＝**取第一项**（构造期接凭据），但按
   「只带凭据、不搬档位语义」落地。判据不是省事：`make_http_feed_source` 是 `feed.h` 里的**公开工厂**，而全仓命中只有
   `feed.h:28` 声明＋`feed.cpp:66` 定义＋`feed_test.cpp` 的 11 处构造（**dated 勘正 2026-12-07 晚（主线）＝现测 10 处**：
   `grep -c 'make_http_feed_source(' updater/tests/feed_test.cpp` → 10；**线 A 自身提交 `aaa1f12` 的树同为 10**，
   且 `aaa1f12..HEAD` 对该文件 0 变更 ⇒ 「11」是当时的计数失实，非后续改码所致。
   「生产侧 0 调用点」的结论不受影响＝排除 `updater/tests/` 与 `feed.{h,cpp}` 自身后全仓 `make_http_feed_source` 命中 0）＝**生产侧 0 调用点**（本笔现测，含并行会话新写的
   `async.*` 三件 0 命中）；把它降为「仅供用例」的内部件要动公开面，且逼每个私有分发宿主自写一份源。加**默认空**的
   两个参数则旧行为可逐字保留并由反向锚钉住。落地＝`feed.h:28-31`（静态头＋`AuthChallenge`）→ 给了凭据即在源内走同一次
   `compose_request_headers`（`feed.cpp:41`）并命中带头重载（`feed.cpp:44`／`http.h:62`），回调否决＝`AuthFailed` 且
   请求根本不发起（`feed.cpp:42`）；不给＝无头 `get(url)`（`feed.cpp:38`／`http.h:58`）。**HTTPS 前缀门按裁定没有搬进源**
   （源不知道 `SecurityLevel`）＝注入路径仍不经那道门（`updater.cpp:53-59` 分岔，门在 `:60`），这条已在
   `docs/api.md` 与 `docs/en/api.md` 同段按现况改写，本稿 §9.2 的 dated 行同步覆写读法。
   实测账＝macOS／Release／全新 binaryDir，**基线＝`5f2a3e2`＋本笔三件、在隔离 worktree 跑**（主树当时有并行会话在途的
   `async.*` 与未提交的 `CMakeLists.txt` 改动，ninja 会自动重跑 cmake 把半截件编进本笔验证链＝假红，故验证迁出主树）：
   `ctest -N` **112**（与 §12.8 登记值逐字相同＝未增删用例，新用例全落在既有 `feed_test.cpp` 的 ⑨⑩⑪⑫ 四块）；
   全量 **111/112**＝唯一红 `cocoa_window_lifetime`（归因见下「未测面」；**首样本曾记作「ctest 退出码 0」不采信**＝
   那条命令是 `ctest | tail -5`，管道把退出码换成了 `tail` 的，同「watch 包装要 `exit $s`」判例）；ASan 更新域 **24/24**，instrumentation 先证后信＝`nm` 命中
   **1803** 个 `asan` 符号＋`libclang_rt.asan_osx_dynamic.dylib` 已在链接面；变异锚**两把**＝①削掉源内 compose
   后 `feed_test` 红在点名断言（`:249-258` 组装头未到／`:270-271` 与 `:281` 单边凭据／`:311-314` 否决未生效）；
   ②把分流条件 `!auth_` 翻成 `auth_` 后红在 `:291-292` 与 `:298-299`（不给凭据必须走无头 `get`）＋`:280-281`
   （只给回调也要走组装），而 ⑨⑫ 不动＝两把刀各揭穿自己那一半，反向锚「非空断言」由 ②证成。
   还原必 `cmp` 逐字节一致＋强制重编才采信回绿（判例＝重建方案 §22 的 K4 假绿；本笔另踩中两次同款＝变异体编译失败时
   **旧二进制仍报 ALL PASS**、`touch -t` 误写过去日期使 ninja 判「no work to do」）。三门禁现测＝`check_line_limit.py` OK（`feed.h` 36／
   `feed.cpp` 78／`feed_test.cpp` 319 行，未加任何豁免）、`format.sh --check` OK（clang-format 21.1.8）、
   `check_docs_i18n_parity.py` OK。**未测面如实记**＝Windows／Linux 编译面与真机未跑、CI 账未收（本笔无推送授权）；
   `cocoa_window_lifetime` 在隔离树（本笔三件已落）全量里同样唯一红，且**单跑 `--repeat until-pass:2`＝一次红一次绿**
   （31.66s Failed／31.74s Passed）＝计时性 flake，非本笔引入；结构侧再钉一条＝该目标只链
   `fns_kernel fns_platform_cocoa`（`CMakeLists.txt:1492`，现测于 `5f2a3e2` 与 `10a166f` 两版同值；**脏工作树里现是
   `:1501`**＝并行会话未提交的 `CMakeLists.txt` 改动把其后行号前移，勿据此改锚）＝与本笔改的 `fns_updater` 无链接关系；§1「下发面」行与 §5 那条（现测 `:124`）里「注入源不带请求头」的旧表述
   按本笔指令**未改写**，其现况只由 §9.2 与本段的 dated 行覆读。README 侧的接入写法（`opt.headers`／`opt.auth` 只演示
   内置路径）本笔未动＝仍待另笔补注入源的凭据写法。
   **本笔自记的一处锚点漂移**＝`feed.h` 按项目惯例补 `#include <vector>`（对齐 `config.h:7` 的显式包含风格），使
   `class FeedSource` 由 `:15` → 现测 **`:16`**，其后声明整体后移（`make_http_feed_source` 现 `:28-31`、
   `make_static_feed_source` 现 `:34`）。本稿 §10（现测 `:212`）与 §12 重测表（`:306`）里的 `feed.h:15` 属改动前锚，
   按本笔指令**未改写**＝读时按 `:16` 换算；code-wiki 两侧的 feed 段（`:11`）已按新值改好。

   **本笔未触及、照旧有效的部分**＝§2 其余行（`updater.h:36/:40`、`service.h:29/:69/:75/:86/:90`、
   `install.h:52`、`manifest.h:20` 本笔已复核仍命中）、§5「v2 强」1–5 条（`updater.h:19-20`、`state.h:30/:35/:37/:58`、
   `keyring.h:16/:39`、`install.cpp:162-177` 未复核＝沿用 §12.8）、§7「默认档与 electron 同构」这条发现、
   §10 其余四条、§11 未核项五条（仍未核）、以及 electron 侧全部行号（本笔无 electron 源树，一律未重测）。

   **dated 复核（2026-12-07 · 线 A 收口后轮，本笔只追加）**：三段状态与一段锚点漂移。

   ① **上文的「CI 账未收（本笔无推送授权）」读作「提交当时成立」**：`aaa1f12` 随后被后续链**顺带带走**入主干＝现测
   `git ls-remote` 两侧（github／gitee）main 同顶 `bcb3418e83d1243b65df61ca4483e487dcbce707`，祖先性由
   `merge-base --is-ancestor aaa1f12 bcb3418` 实证（区间 `5f2a3e2..bcb3418` 共 25 笔）。带走过程未改写本车道代码＝
   bcb3418 树里三件哈希逐字等于隔离实测件（`feed.h 232415c1…`／`feed.cpp b2af3c48…`／`feed_test.cpp 66c8ae2d…`）。
   线 A 自身仍没有 push／dispatch／tag；bcb3418 的三面 CI 账属线 D 收账范围，本笔未自核。

   ② **用例数口径**：本稿与 §12.9 记的 `ctest -N`＝112 是 **`5f2a3e2` 基线**上的值（当时不含线 B 未提交的
   `CMakeLists.txt` +9 与 `async.*`）。主干现已含这些新件，**勿把 112 当作 `bcb3418` 的用例数**引用。

   ③ **`config.h` 新漂移＝`5165508` 造成，与本车道改动无关**：该笔往 `config.h:62-63` 插了两行 Windows
   Authenticode 注释，使 `≥62` 的行整体后移 2＝默认档 `security_level` 由 `:62`→现测 **`:64`**、静态头 `headers`
   由 `:64`→现测 **`:66`**、回调 `auth` 由 `:66`→现测 **`:68`**；`:61` 及以上不动（现测 `InstallPolicy`
   `:24-28`、`SecurityLevel` 枚举 `:41-44`、`install_policy` 默认 `:57` 仍逐格命中）。

   ④ **本笔已就地改好的**（中英成对，共 12 处）＝`docs/api.md:600/:602`、`docs/en/api.md:1404/:1406`、
   `code-wiki/08-updater.md:81/:89/:111/:112`、`code-wiki/en/08-updater.md:83/:91/:113/:114`。

   ⑤ **按「本稿只追加不删」未改写、留给锚点口径收口一遍的清单**：本稿现测 `:51`／`:87`／`:128`／`:176`／`:201`／
   `:359`／`:365`／`:372` 八处（`git blame` 逐行归 `5f2a3e2`＝本车道早前写入）与 `:291` 一处（归 `4ab6b16`）里的
   `config.h:62`／`:64`／`:66`，一律按 ③ 的映射读，现值＝`:64`／`:66`／`:68`；仓内另有
   `docs/updater-v2-rebuild-plan.md:602/:912` 两处 `config.h:62` 与 `docs/evidence/fns-updater-real-20261207/README.md`
   一处（线 D 件）＝同映射换算，无需回读源码。**反向锚**＝今后谁再往 `config.h` 前段加行，本映射一并失效，引用前现测。

   ⑥ **上文那条「README 侧接入写法……仍待另笔」已兑现**：`README.zh-cn.md`「私有源：请求头与鉴权回调」段现含注入源的
   凭据写法（两参示例＝`feed.h:28-31`／档位门不随凭据来＝`updater.cpp:60` 只管内置路径／自写源仍先验签再解析），
   code-wiki 两侧那句待办措辞已按现况改写。英文 `README.md` 只讲档位不讲接入，本笔不在它里面新开段。

   **dated 换算落笔（2026-12-07 23:3x · 主线）**：上文 ⑤ 那份「留给锚点口径收口」的清单由主线改写完毕。

   - **本稿 11 格＋重建方案 2 格已改成现值**（`:64`／`:66`／`:68`）＝本稿现测 `:57`／`:61`／`:97`／`:138`／`:186`／
     `:211`／`:301`／`:367`／`:369`／`:375`／`:382` 与 `docs/updater-v2-rebuild-plan.md:602/:912`。其中 **`:57` 与 `:367`
     不在 ⑤ 的九格里**（⑤ 按 `config.h:NN` 字面串枚举，漏了「`config.h:41-44`／`:62`」这类**裸写法**＝本稿
     `:57`／`:367`，bcb3418 版坐标 `:47`／`:357`）。**判例**＝同类换算扫描必须同时吃「裸反引号冒号」形态，
     只 grep `config.h:` 会少两格。
   - **两处不改写**＝`docs/evidence/fns-updater-real-20261207/README.md:122` 与
     `docs/evidence/updater-downstream-20261207/inventory.md:25`＝证据目录原件按「归档件不回填」处理，换算靠 ③ 现读。
   - **③ 的归属勘正**：`docs/updater-v2-downstream-migration.md` 漂移表原把成因写成「线 A 在 `:60-63` 插入」＝车道与
     落点都不实。现测该笔是 `5165508`（12-07 20:55，标题「立 Windows 可移植性清单（D1–D6＋CPack 版本类）」，正文自陈
     「`config.h` 只在 `security_level` 注释里补 D3／D4 的后果」）＝**线 D 清单笔**，hunk `@@ -59,6 +59,8 @@` ⇒ 两行落在**新
     `:62-63`**；线 A 在该头只有 `982cc05`（17:54，改值不改行 ⇒ 零位移）。映射值本身两边一致，已就地把「成因」列改成现读。
   - **反向锚**＝本稿 §12.9 ③⑤ 段（现测 `:451-453`／`:461-462`）里的 `:62`／`:64`／`:66` 是**故意留下的旧锚叙述**（它们
     记录的正是「旧→新」映射），今后任何换算笔都不该顺手改那几行；本轮 diff 逐行只落上面 11＋2 格，可当作用域判据。

   **dated 计数覆写（2026-12-07 23:3x · 主线）**：上文 ② 与本稿 `:63`／`:238`／`:321` 那串五态势 **88／112／114／99／125**
   经顶面重测已不是现值。现测＝五棵全新 configure（`build-cnt20-*` @ 顶 `5de7b1b`）**88／113／115／99／126**；与旧树
   `build-cnt10-*` 的用例名逐字差集**只有 `async_download` 一条**（WP-12 注册，随 `FENESTRA_ENABLE_UPDATER=ON` 生效，故
   off／仅 BACK 两档仍 88／99）。**活面已就地改写**＝`code-wiki/08-updater.md` §11 新第 7 项与 `code-wiki/11-testing-quality.md`
   的顶面轮 dated 行（中英各一份，含 CMake 逐格换算）；**保留为存档**＝本稿那三格历史值、`docs/capability-matrix.md` ②′
   （自钉 `build-cnt10-*` 树名）与 `docs/catchup-release-chain.md` 的 WP-11 行（自钉 `build-wp11`）。另注：本稿引用的
   **ASan 更新器子集 24/24** 是 WP-10 时代的运行账，WP-12 后未重跑，勿当现值。

**dated 搬家／拆分锚点映射（2026-12-08 00:05 · 主线）**：本轮把全量跟踪 markdown（68 份，除 `docs/evidence/`）的 `path:line` 锚点逐格现读，抓到一类系统性残面＝**v1 整棵树改名为 `updater-back/`（`fns/updater` → `fns/updater_back`）＋ `7c14921` 超 500 行拆分**之后，若干文档仍写**搬家前的路径**去引 v1 论述。特征是**号对、树错**：行号在 v1 原件上逐字命中，但按字面读会落到 v2 同名件（其中三格已越界可被行长判据抓到，其余落在界内＝静默错树）。逐格真源（每格本笔自行 `sed`/`grep` 复核，非沿用旧表）：

| 旧锚（文中现写） | 出处 | 现读真源 | 判据 |
| --- | --- | --- | --- |
| `updater/include/fns/updater/updater.h@654efc2:76-78` | 本稿外的 `docs/updater-electron-direction.md:40`／`docs/updater-v2-rebuild-plan.md:106` | `updater-back/include/fns/updater_back/updater.h:76-78` | :76＝「手动触发的更新检查与下载；不包含自动轮询，也不执行安装器。」；v2 同名头仅 **56** 行 ⇒ 越界 |
| 裸 `updater.h:77-78`／`:89-98` | `docs/updater-electron-direction.md:41` | 同上头 :77-78／:87-90 | :87＝`check_now()` 声明、:90＝「大小与 SHA-256 校验是内部步骤，不提供可单独调用的公共 API。」；**裸名现同名两棵＝歧义写法，今后须带目录** |
| `updater/include/fns/updater/updater.h@654efc2:87` | `docs/catchup-window-system.md:4` 注记 | `updater-back/include/fns/updater_back/updater.h:87` | 行号同值＝纯搬家，无位移 |
| `updater/src/updater.cpp@654efc2:104-121`／`:154-166` | `docs/updater-electron-direction.md:24`／`:42` | `updater-back/src/updater.cpp:104-121`／`:154-166` | :104-107＝`temp += ".tmp"` ＋ `ios::trunc`；:156／:160／:164＝连续 `discard()`。v2 同名件 **166** 行，同区间是「第四步：验签之后才允许」⇒ 界内错树 |
| `updater/src/updater.cpp@654efc2:311-320` | `docs/updater-win-apply.md:29` | `updater-back/src/updater.cpp:311-320` | :311-312＝`release_seq == cursor->seq` 且版本不符 ⇒ `ReplayDetected` |
| `src/kernel/fs_commands.cpp@5db2bfe:210` | `docs/fs-write-guard.md:32` | `src/kernel/fs_commands.cpp:170`（同文件） | :170＝`descriptor.serial = true;  // 同名串行：避免并发写同一文件`；239→199 归因＝`7c14921` 拆分笔，非语义变更 |

**同轮排除的假阳性（勿再当缺陷追）**：`code-wiki/08-updater.md:119`／`code-wiki/en/08-updater.md:121`、`docs/api.md:634`／`docs/en/api.md:1440`、`docs/updater-v2-rebuild-plan.md:706` 的 `electron_feed.cpp@84ff572:406`，与 `docs/updater-v2-rebuild-plan.md:811` 的 `updater/src/electron_feed.cpp:408`＝**「源列表条目 :CMakeLists 行号」**写法，不是源文件行号。现测 `CMakeLists.txt:408` 正是 `updater/src/electron_feed.cpp`；`406` 是该条首次入库笔 `84ff572` 时的行号（WP-10 列），换算表本身正确。另 `NO-SUCH-PATH` 128 条基本＝跨仓引用（mote `shell/…`、mdpad `src/…` 与 `mdpad/generated/command_registry.gen.cpp:216-225`、electron 上游 TS），本仓 `generated/command_registry.gen.cpp` 只有 56 行属正常。**残留风险面**＝v2／`updater-back` 同名件的**界内**锚点共 61 格，行号判据抓不到语义错树，只能靠带目录写路径或人工读；本轮只对上述六格下结论，余者未逐一判语义。

**dated 跨仓锚点现读（2026-12-08 00:38 · 主线）**：上一块只管本仓搬家面；本轮把工具
`scripts/fns_doc_anchor_sweep.py`（本笔同入库）跑全量，现测
`pin=HEAD docs=68 checked=1505 in-tree=504 bare=497 cmake-entry=4 shorthand=4 ambig=18 ambig-bare=370 shadow=3 HARD=20 CROSS=21 SHADOW=3`。
三层判读：

- **HARD=20 无新缺陷**＝已登记旧锚（本块上一表的 6 格真源＋我自己 dated 块里字面引述的同一批，共 12 格）
  ＋ `updater/src/electron_feed.cpp@84ff572:406` 5 格（＝**历史 CMakeLists 条目线**，现树条目在 `:408`，
  长度判据抓不到，见上一块末段）＋ `src/kernel/fs_commands.cpp@5db2bfe:210` 3 格（真值现 `:170`，上一块已给）。
- **CROSS=21＝下游面同步失效**（下游各仓 12-07 集体做「拆分超长源码」，本仓引的行号随他们漂移；
  行号一律读各仓 **HEAD blob**，不读工作区——同一件工作区 98 行 vs HEAD 48 行的漂移窗本轮实测过）：

| 旧跨仓锚 | 本仓出处 | 现读真源（钉下游 HEAD） | 判据／置信 |
| --- | --- | --- | --- |
| `mote/shell/fenestra_win/mote_fenestra_win_shell.cpp@b1c2ece:691-693`（框架 fs） | `docs/capability-matrix.md:128` | mote `shell/fenestra_win/mote_fenestra_win_window.inc:13` | 高＝旧基线 `b1c2ece`（1907 行，拆分笔 `ac0cb95`）该行与新行逐字同 |
| 同件 `:884`（拖放） | `:159`／`:877`＋en `:710` | `mote_fenestra_win_window.inc:206`（调用行 `:205`） | 高＝逐字同 |
| 同件 `:962`（菜单） | `:405`／`:875`＋en `:708` | `mote_fenestra_win_window.inc:284`；`BuildMenu` 本体已移 `mote_fenestra_win_menu.cpp:202` | 高 |
| 同件 `:1561`（对话框） | `:112` | `mote_fenestra_win_close.inc:35`（弹框调用本身 `:33`） | 高 |
| 同件 `:1721`（多窗口） | `:185`／`:879`＋en `:712` | `mote_fenestra_win_app.inc:43`；引「多窗口」宜用 `:41`（`create_window`）／`:45`（`window_count`） | 高 |
| 同件 `:76`（`LogLine`） | `:388`／`:782`＋en `:609` | `mote_fenestra_win_support.inc:1`（旧锚本身是函数体的 `{`，函数头在旧 `:75`） | 中 |
| mote mac 面 `shell/fenestra_mac/mote_fenestra_shell.mm`（同格引用） | `:128`／`:159` | 件仍在 HEAD 但已拆薄（284 行）：框架 fs＝`:13`，拖放＝`:212`（旧 `:276` 失效）；`MoteSavePanel` 现 `mote_fenestra_document.inc:163`（旧 `:599` 越界） | 高 |
| `xiaotu-inventory/shell/win/main.cpp@6f7d1aa:1844`（单实例） | `:144`／`:779`／`:896`＋en `:606`／`:730` | **两仓同名**（mote HEAD 197 行／xiaotu-inventory HEAD 250 行）；按行标签 `xiaotu-inventory` 现读＝`shell/win/main.cpp:238` | 高＝拆分笔 `0d83ae4`（12-07），前顶 `6f7d1aa` 该件 1962 行 |
| `xiaotu-inventory/shell/win/main.cpp@6f7d1aa:1198`（关于框） | `:344`／`:781`／`:899`＋en `:608`／`:733` | **未定位**＝xiaotu HEAD 对「关于框」「编译期宏」「show_about」0 命中，`shell_log.cpp:33` 形似非同一函数体 | 残项：按符号名再查，勿凭猜钉行号 |

- **SHADOW=3＝同名遮蔽**（工具降级，不记 HARD）：`mdpad/generated/command_registry.gen.cpp:216-225`
  本仓树内该件仅 56 行、mdpad 同名件 259 行界内＝文档意图是 **mdpad** 件。今后跨仓格子写全
  `mdpad/generated/…` 或带仓名前缀，工具已支持剥仓名前缀解析。
- **接门前置（若要进 `quality`，本笔只入库工具、不接门）**：映射表两块的「旧锚」列本身即死锚，
  接门前须先把它们改成不被解析的书写形（去反引号或改 `path@rev:line`），否则门恒红＝假阳性；
  跨仓面**永久不进门**（他仓自成链，本仓 CI 无权对它红）。

**dated 残项收口（2026-12-08 00:41 · 主线）**：上表末行的「关于框＝未定位」已按符号名查到底，
结论比行号漂移更重＝**下游产品形态变了，不是本仓锚点写错**（判据全读 xiaotu-inventory 的 HEAD blob）：

- 该原生关于框 `f5af8e8`「双端补全关于菜单」引入（`show_about()`＋`kMenuIdAbout=1001`＋「帮助→关于」菜单栏），
  又被 `5e93802 refactor(shell/win): 撤掉原生菜单栏，界面全部交给 WebView 与 mac 壳一致` **删除**：现读 HEAD
  在 `shell/` 下对 `show_about`／`kMenuIdAbout` 0 命中，只有历史发布说明留痕（`docs/release-notes-1.0.25.md:5`）。
- 旧锚在前顶 `6f7d1aa` 已退化成**孤儿注释**（注释 :1198-1199 下方直接是 `output_tail`）＝注释与函数体在
  12-07 拆分笔 `0d83ae4` **之前**就已分离，所以本仓的行号长度判据当时抓不到它＝行号门对「注释还在、本体已搬」天然盲。
- 现真源＝应用内「系统 → 关于与诊断」页：`web/app/system.js:29`（标题）／`web/app/system.js:41-47`
  （版本＋构建号＋profile／编译器／构建时间）；能力表 `docs/EDITIONS.md:125`（`system.diagnostic`）；
  文案旁证 `shell/win/update_guard.cpp:151`（兜底提示引导用户去「系统 → 关于」核版本）。mac 侧原生面板仍在：
  `shell/mac/app_lifecycle.mm:50`（`showAboutPanel:`）＋`:67-68`（credits）；编译期宏同源＝`shell/win/CMakeLists.txt:174`
  （注入）与 `shell/win/shell_log.cpp:72`（启动日志使用）。
- 对本表口径的影响＝涉「Windows 有壳自带关于框」的引用格不再成立；可继续成立的**不变量**是「关于信息的版本号
  与构建号来自编译期宏、与更新引擎上报值同源」。本笔只追加、不改写那几格正文，改写等用户放开「对比稿只追加不删」口径。
- **同日勘正（00:43，原标 00:50＝墙钟实测在前，按现读改正）**：上表头那行 `HARD=20 CROSS=21 SHADOW=3` 是那次打印时的**旧树**读数，
  钉本仓 HEAD（`21cc0b0`）重跑得 **`HARD=22 CROSS=24 SHADOW=4 ambig=21 ambig-bare=378 checked=1521`**＝以本行为准。
  多出的两格不是新缺陷＝同一批已记账旧锚的**另一处字面引述**（fs 写守卫格、electron feed 条目线格）。
  本项本身就是「接门前置」那条的实证：**带反引号＋`:行号` 的引述形一律被工具解析**，改写这些格时若不落成
  非解析形（去反引号或 `path@rev:line`），每追加一块就多两格假阳性。故本块的死锚只以名称引述，
  新增行号锚一律钉下游现读 HEAD 且实测界内。

**dated 接门前置落地（2026-12-08 00:57 · 主线）**：上条前置本轮走完。把 §12 两张映射表的「旧锚」列、
各文档 dated 校正块里字面引述的死锚、以及正文那批死锚，共 **33 格／10 份文件**统一改成**钉树书写形**
`path@rev:line`（跨仓格另补仓名前缀）＝其中 29 格钉 rev、4 格只补前缀。正文叙述与行号一字未动＝改的是
**引用形**不是历史值；所以 `docs/updater-electron-direction.md:255` 那句「本稿正文按『历史正文不改写』
保留原样」按此读＝路径与行号不动、只补钉它所属的那棵树。

钉的树（每格本笔自行现读复核，非沿用旧表）：

- `updater/include/fns/updater/updater.h@654efc2`／`updater/src/updater.cpp@654efc2`＝**`4809c8e^`**（WP-1
  改名笔的父）：该树头 106 行、源 394 行；:76＝「手动触发的更新检查与下载；不包含自动轮询，也不执行安装器。」、
  :87＝`check_now()` 声明、:104-107＝`temp += ".tmp"`＋`ios::trunc`、:156／:160／:164＝连续 `discard()`、
  :311-312＝`release_seq == cursor->seq` 且版本不符 ⇒ `ReplayDetected`。
- `src/kernel/fs_commands.cpp@5db2bfe`＝**该稿落笔时的树**（锚在那一刻是现值，非旧锚）。判例两条：
  ①我先按 `7c14921^`（现测＝`57867ca`）钉，那棵树 `descriptor.serial = true` 落在 **:586**＝**钉错树仍是死锚**，
  行号对不上才是证据；②上表与 `docs/fs-write-guard.md:140` 那句「239→199 归因＝拆分笔 `7c14921`」**方向反了**，
  现读链＝`7c14921`（12-04 07:21，把该件 615→239，拆完 serial 恰在 :210＝**零位移**）→ `5db2bfe`（18:46，239 行、
  serial :210）→ **`19976c6`**（19:00，239→199，serial 移到 :170）→ HEAD 仍 :170。祖先性三跳
  `merge-base --is-ancestor` 逐对实测。故本格的漂移笔是 `19976c6`（#19 WP1 写侧守卫落面），不是拆分笔；
  「现读真源＝:170」不变，只改归因（本条归因段 00:58 补测，块头 00:57＝钉树改写完成的那分钟）。
- `electron_feed.cpp@84ff572`（源列表条目首次入库笔）：该树 `CMakeLists.txt:406` 正是 `updater/src/electron_feed.cpp`
  （现树 :408）⇒ 这类格在钉树后归 `cmake-entry`，本仓计数由 **4 升 11**。
- 跨仓两格＝`mote/shell/fenestra_win/mote_fenestra_win_shell.cpp@b1c2ece`（该树 1907 行，:691-693＝
  `setReadAccessRoot(profile)` 前导判据逐字复核）／`xiaotu-inventory/shell/win/main.cpp@6f7d1aa`（该树 1962 行，
  :1844＝`CreateMutexW(nullptr, TRUE, kInstanceMutexName)`、:1198＝关于框注释头）＝**顺带解掉上表那条
  「两仓同名 `shell/win/main.cpp`」歧义**：带前缀＋带树，工具无需再靠行标签猜。

工具同笔升级（`scripts/fns_doc_anchor_sweep.py`）：**钉树不是逃逸口**——文件清单、行长、CMakeLists 条目线一律
改从 rev 读（清单源由 `ls-files` 换成 `ls-tree REV`），rev 在**所有**仓都解析不了才记 `BAD-REV`（跨仓基线在本仓
无此对象属正常，故首版判式写反时把三格跨仓钉树误红成 `BAD-REV`，已改）。变异自证三刀同落本稿 `:497` 一格：
钉错树（`@HEAD`）→ `OUT-OF-RANGE len=56`；对树错号（`:76-120`）→ `OUT-OF-RANGE len=106`＝证明取的是**被钉那棵树**
的行长而非 HEAD；假 rev（`@1234abcd`）→ `BAD-REV`。另在 /tmp 最小仓独立复跑同款五判据（钉旧树放行／钉新树红／
未钉红／假 rev 红／条目线按旧树归 `cmake-entry`）。还原后该件与基线 md5 逐字节同（`8bbc0449725a89e6bfe192e373a1a82e`）。

后置现测（钉本仓 HEAD）＝`pinned=29 in-tree=502 bare=491 cmake-entry=11 shorthand=4 ambig=19 ambig-bare=378
HARD=0 CROSS=21 SHADOW=0`，`--strict` rc=0（改前同树读数为 `HARD=22 CROSS=24 SHADOW=4`，见上条勘正）；
同轮 `check_docs_i18n_parity.py`／`fns_cmake_anchor_cells.py`／`check_line_limit.py` 均 rc=0。余 **21 格 CROSS**
全在 `docs/capability-matrix.md` 中英正文（24−3＝本稿表内那三格已钉树转绿）＝下游漂移、上表已给现读真源，
按口径**永久不进门**。**接门仍只差一步**：照 `docs.yml:18` 那条 parity 步的形态加
`python scripts/fns_doc_anchor_sweep.py --strict`＝本笔**不接**，等词。

**dated 接门落地（2026-12-08 01:16 · 主线）**：上条末句的「本笔不接」按后续授权作废，门已接在
`.github/workflows/ci.yml` 的 `quality` 作业（**不接 `docs.yml`**＝那个按 `paths: docs/**` 过滤，
只动 `code-wiki/**` 的笔会整批绕过）。三步形态：

- `actions/checkout@v4` 加 `with: fetch-depth: 0`。这条不是装饰：反证实测＝把本笔工作树原件拷进
  `git clone --depth 1 file://…` 的浅克隆跑 `--strict --fen-only` → **`HARD=26` 全为 `BAD-REV`、rc=1**
  （浅检出里没有 `654efc2`／`21cc0b0` 这些历史对象）＝浅检出直接把钉树面判成一片假红。
- `Check doc path:line anchors`＝`python3 scripts/fns_doc_anchor_sweep.py --strict --fen-only`。
  新旗标 `--fen-only`＝**CI 口径**：runner 上没有兄弟仓检出，全量口径在那面会假红（实测同树不带该旗标
  ＝`HARD=160`）。它把两格降级为不进门——①带仓名前缀的锚＝作者已声明归属他仓，记 `cross-skip`
  （现测 8 格）；②本仓树里没有、又没声明归属的裸路径＝**无从判定它属于哪个仓**（现测 130 格，如
  `shell/fenestra_win/mote_fenestra_win_window.inc`＝mote、`http.h`＝relayup），只报 `[UNRESOLVED]`
  （截前 20 条＋总数）。**代价如实记**：CI 面因此不拦「本仓件改名后的裸路径断链」——本仓越界与钉树不实
  两类照旧拦得住（＝本门要防的主类），全量口径仍留本地人工跑。CI 现测＝`pinned=29 cross-skip=8
  unresolved=130 HARD=0 CROSS=0`、rc=0。
- `Run doc-anchor gate tests`＝`scripts/test_fns_doc_anchor_sweep.py`（新增，13 测：钉旧树放行／钉新树红／
  未钉红／假 rev 红／条目线按被钉树读／行号读树不读工作区／他仓漂移记 CROSS 不记 HARD／
  钉他仓 rev 不折 `BAD-REV`／`--fen-only` 三面）。fixture 自建两棵互为反证的树（c1＝件 3 行＋条目在
  CMakeLists:5，c2＝同件 10 行＋条目挪到 :3），不依赖任何兄弟仓现场。四刀变异各落点名断言：条目表改读
  HEAD→2 红；行长改读 HEAD→`test_pinned_out_of_range_is_red` 红；`BAD-REV` 判式退回「本仓解析不了」→
  `test_pinned_cross_repo_tree_passes` 红；削掉 `cross-skip` 分支→`test_fen_only_skips_declared_cross` 红。
  还原后工具与基线 md5 逐字节同（`71f2eb723b98246b2a0c70c09cfaee0d`）。
