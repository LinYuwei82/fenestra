# 自动更新便利层设计：UpdaterService / latest.yml 方言 / 断点续传 / 资源层增量

> 状态：**设计稿，待批准**（先设计后实现；本文件批准前不动代码）。
> 来源：2026-12-07 会话裁决——范围＝服务层＋feed 方言，并追加断点续传与资源层增量；
> **信任根不降级**（Ed25519 信封＋`release_seq` 保持强制）。行号锚点对 main `b14dac3` 逐条复核。
> 体例对齐 `docs/updater-win-apply.md` 与 `docs/shell-http-commands.md`（裁决用 D1…Dn，工包用 WP-x）。

## 1. 目标与边界

**目标一句话**：在不移动信任锚的前提下，把 electron-updater 的「分发便利性」补进 `fns_updater`——
宿主从「自己写编排」变成「订阅一个服务」，feed 能吃 electron 的字段语义，弱网重试不再从零开始，
资源更新不必重下整个包。

本轮做四件事：

- **WP-A 断点续传**：`Range` 请求＋半截文件复用，重试成本从「整包」降到「差额」。
- **WP-B latest.yml 方言**：electron 字段语义（`sha512`／`files[]`／`releaseNotes`／渠道文件）落到 fenestra 的签名信封内。
- **WP-C＋WP-D 资源层增量**：多产物清单＋**文件级**增量（逐文件摘要，只取变更文件），不引入字节级补丁器。
- **WP-E UpdaterService**：轮询、静默下载、退出时安装的可选服务层＋事件回调。

**边界（明确不做）**：

- **不做 blockmap／字节级差量**。理由不是「难」，是**前提不成立**：字节级差量要求本地留存上一版安装包的**原字节**，
  而今天的落盘纪律是「`dest + ".tmp"` 以 `ios::trunc` 打开、任何失败即删」（`updater/src/updater.cpp@654efc2:104-121`），
  装完不留参照物；要补的是「参照物留存策略＋分块重建器＋发布链产 blockmap＋容器可复现」四件套，
  其中重建器是本模块**唯一直接决定落盘字节的新解码器**。而 electron 做 blockmap 的动机是 80–250 MB 的包体，
  fenestra 复用系统 WebView，包体在几百 KB 到几 MB 量级——省的带宽接近零，多出的攻击面是全模块最大的一笔。
  **重开条件**（任一成立才重新立项，且只挑一个容器先做）：① 某个 dogfood 应用交付包实测 ≥ 50 MB；
  ② 出现带宽受限的投放环境（弱网／按流量计费的下发面）成为一等需求。
- **不引入客户端 YAML 解析器**（见 D3：方言的 YAML 只出现在发布链一侧）。
- **不降级信任根**：不接受裸 `latest.yml` 作为真源，不新增「通道可信」档，不改「先验签 → 后解析 → 再校验 → 原子落盘」的顺序纪律。
- **不动 `pre_apply` 与 `relaunch` 的既有契约**（`updater/include/fns/updater/apply.h:20-26`、`:82-87`；
  `docs/external-events.md` §13.1–13.2）。服务层只能复用它们，不能另开一条绕过它们的通道。
- **不改 macOS／Linux／Windows 各 `ApplyStrategy` 的落地语义**（WP-D 新增的是**策略实现**，不是既有策略的行为）。

## 2. 现状盘点（证据，main `b14dac3`）

| 事实 | 锚点 |
| ---- | ---- |
| 公开契约明文排除自动化：「手动触发的更新检查与下载；不包含自动轮询，也不执行安装器」 | `updater/include/fns/updater/updater.h@654efc2:76-78` |
| 校验（大小＋哈希）是编排内部步骤，**故意**不提供可单独调用的公共 API | `updater.h:77-78`、`:89-98` |
| 流式下载：`dest + ".tmp"`、`ios::trunc` 每次从零开始，任何失败/取消即 `discard()` 删半截件 | `updater/src/updater.cpp@654efc2:104-121`、`:154-166` |
| 校验门在**末尾**：先 `downloaded != size` → `SizeMismatch`，再 `hasher.hex_digest()` 比对 → `HashMismatch`，都过才 `rename` | `updater.cpp:179-195` |
| 重试 `max_attempts` 只对 Network/HttpStatus 生效，且每次重进整包下载 | `updater.h:50-57` |
| `HttpClient` 只有 `get(url)` 与 `get_stream(url, sink, stop)`，**没有请求头入口**；契约钉死「sink 只在确认 200 后调用，非 200 零交付」 | `updater/include/fns/updater/http.h:25`、`:28-33`、`:34-59` |
| kernel 传输层**已具备**续传所需的两个条件：追加式请求头 `HttpRequest.headers`、`stream()` 返回最终状态码 | `include/fns/kernel/http_transport.h:39`、`:84-86` |
| 同一「200 才交付」契约在 kernel 侧也钉着，两侧要一起改 | `http_transport.h:14-15` |
| 清单 payload 是**每平台单产物**：`schema/version/release_seq/url/sha256/size/notes/channel`，无 `artifacts[]` | `scripts/gen_release_manifest.py:156-164` |
| 信封由 `fns-sign` 生成，只含 `payload`＋`signature`（**不产 `key_id`**） | `tools/sign/src/main.cpp:87-88` |
| `release_seq` 两个来源：GitHub CI＝`GITHUB_RUN_NUMBER`；fns CLI＝远端 tag 计数 +1 | `.github/workflows/release.yml:80`、`:119`；`tools/cli/src/release_stages.cpp:217-223` |
| 防重放游标在 `check_now` 内提交，**先于**下载与安装 | `updater.cpp:290-316`（`commit_seq` 在 `:316`） |
| 清单方言已有注入缝：`ManifestProfile::supports(schema, product)`＋`parse()`，且硬约束「profile 不验签、不判版本/渠道」 | `updater/include/fns/updater/manifest.h:65-83` |
| `UpdateInfo` 只有 `sha256_hex`，无摘要算法维度；`size==0` 表示清单未声明、跳过大小校验 | `manifest.h:39-47`、`:44` |
| JSON 是手写的（325 行），支持嵌套对象与对象数组；**全仓无任何 YAML 解析器**（根级 `third_party/` 只有 stb／webview2，TweetNaCl 另在 `updater/third_party/tweetnacl`） | `updater/src/json.cpp`、`updater/src/json.h:12-23` |
| 目录形态资源是现成的：`make_directory_asset_provider`＋`RuntimeConfig::asset_root`，`FNS_DEV_ASSETS` 可覆盖 | `src/kernel/asset.cpp:265`、`src/kernel/runtime.cpp:138-143`、`docs/api.md:31-32` |
| 但默认交付形态是**内嵌资源**（`fns embed` → `assets.gen.cpp`），非外置目录 | `README.zh-cn.md` 自动更新/嵌入章节、`CMakeLists.txt:1372+` |
| 退出面只有 `app.quit_requested` 事件与 `intercept_app_quit`／`quit_guard`，**没有专用 shutdown hook**；且两者互斥（同配置时 `quit_guard` 优先） | `include/fns/kernel/runtime.h:328-329`、`runtime_config.h:32-40`、`:112-120` |
| 退出拦截的**平台能力不对称**：macOS 覆盖 Cmd+Q；Windows 另覆盖可取消的 `WM_QUERYENDSESSION`；Linux 会话结束/SIGTERM 只能发最终收尾通知、**不能据此承诺取消** | `runtime_config.h:112-120` 及其上方注释 `:36-39` |
| 更新模块默认不编译，显式开关；体积门与行数门都在 | `CMakeLists.txt:233-234`、`scripts/check_line_limit.py:14`（500 行）、`scripts/check_binary_size.py` |
| 消费链三条：mdpad 在用（真机 0.1.0→0.2.0 PASS）、mote 桥接仅未提交工作树、xiaotu 走 Sparkle 自研 | `docs/capability-matrix.md:187-210` |
| 契约文本三处需同步：README 自动更新章、api 文档、能力矩阵 §3.7（中英对偶受 i18n parity 门约束） | `README.zh-cn.md:534-684`、`docs/api.md:558`、`docs/en/capability-matrix.md:213`、`scripts/check_docs_i18n_parity.py` |

## 3. 裁决建议

### D1 · 分层原则：服务层只**组合**原语，不新开公共 API（倾向，需认可）

`UpdaterService` 的全部网络与落盘动作都经由既有 `check_now` → `download_now`/`download_async` → `apply_update` → `relaunch`。
判据形态＝**静态检查**：`updater/` 内除 `updater.cpp` 既有编排外，任何新 TU 不得直接调用 `sha256`/`base64`/`verify` 层
（沿用 `scripts/check_deprecated_apply.py` 的闸门先例，而不是靠评审记忆。dated 2026-12-07：该脚本已随
重建方案的裁决 A 删除——新模块根本没有 v1 单参重载，静态门成了空断言；本段的「判据形态＝静态检查」思路仍成立，
落地时按新模块的门重设作用域。）

理由：本模块的安全价值不在某个步骤，而在**步骤拆不开**（`updater.h:77-78` 是明文契约）。自动化最容易犯的错，
就是把「先查后装」重写成一条新的快捷路径。

### D2 · `UpdaterService` 形态：宿主注入节奏，退出安装分两档（**含两个待裁点**）

新头 `fns/updater/service.h` ＋ 独立 TU，全部落在 `FENESTRA_ENABLE_UPDATER` 门内（`CMakeLists.txt:233`），默认构建零增量。

- **状态与回调**：`Idle / Checking / UpToDate / Available / Downloading / Ready / Applying / Failed`，
  单一状态快照＋`on_state` 回调（对齐 electron 的 checking/update-available/progress/downloaded 事件流，但**不**在框架内建 UI）。
- **节奏**：`poll_interval`＋首次启动延迟＋指数退避＋抖动；**单飞**（同一时刻至多一次 check、至多一次 download）。
  默认＝不轮询（`poll_interval = 0`），即「服务存在但不动」，避免升级默认行为。
- **不订阅事件总线**：服务不自行挂钩 `app.quit_requested`，而是暴露 `on_app_quit_requested()` 由宿主在退出路径调用。
  理由＝把「何时可以杀进程」留在宿主手里（这是 electron-updater 最容易出事故的一段），且 updater 不必新增对 `Runtime` 的依赖。
- **待裁点 Q1｜安装落在哪一刻**：`relaunch()` 成功**不返回**（POSIX `execv`／Windows `CreateProcessW`＋`ExitProcess`，
  `apply.h:82-87`）。在「用户点了退出」这条路径上直接 relaunch，等于把退出偷偷变成重启。
  倾向＝三档全部由宿主显式选择、**默认不装**（服务只查到并下好包），默认档见 §6 Q1。
- **待裁点 Q2｜`pre_apply` 谁来回话**：静默下载可以自动，**安装确认不可以**。倾向＝服务把 `pre_apply` 原样透传给宿主注入的
  回调，返回 false 即 `Cancelled` 并保持 `Ready` 态（包留着，下次退出再问），绝不自动重试到用户面前。
- **退出拦截不能自建第二套**：`intercept_app_quit` 与 `quit_guard` 互斥、同配置时 `quit_guard` 优先
  （`runtime_config.h:34-35`）。服务层若另起一个"退出前问一句"，配了 `quit_guard` 的应用会出现两次确认框。
  倾向＝安装确认挂在 `quit_guard` 的既有收尾链**之后**（`save` 已跑完、dirty 已解决），而不是并列第三个拦截点。
- **平台可承诺的范围不同**（决定"退出安装"能宣传到哪）：macOS/Windows 的退出与 `WM_QUERYENDSESSION` 可取消，
  Linux 会话结束/SIGTERM **只能收到最终通知**（`runtime_config.h:112-120`）——那里不能保证"来得及装完"。
  所以 `ApplyThenExit` 只在**应用主动退出**路径上可靠；关机/注销路径要么明确不支持，要么退化成
  "下次启动时补装"（后者其实是更稳的默认，见 Q1）。
- **自动轮询的幂等前提**：游标在 check 时就提交（`updater.cpp:316`），所以「查过但没装成」不会被自己的 `release_seq` 判成重放。
  这条今天只是语义推论，**进服务热路径后必须有用例钉住**（同 seq＋同 version → 放行；同 seq＋异 version → `ReplayDetected`）。

### D3 · latest.yml 方言：YAML 只出现在发布链一侧（倾向，且这是本轮最关键的取舍）

> **dated 覆写（2026-12-07 · WP-10）**：本节的两条主张——「YAML 只出现在发布链一侧」与「客户端零新
> 解析器」——已被用户的「降维兼容」定调和 WP-10 落地**覆写**＝客户端现在可以直接读第三方 feed 上的裸
> `latest.yml`（`make_electron_feed_source`，只在 Simple＋未登记公钥时有意义、清单地址无条件 HTTPS、
> 裸清单没有作者性证据这条边界照旧如实记）。下面正文按当时取舍原文保留，不当现状读；现状真源＝
> `docs/updater-v2-rebuild-plan.md` §21 ＋ `code-wiki/08-updater.md` §10 ＋ `docs/api.md` 的
> `electron_feed.h` 段。同理，文首第 31 行「不接受裸 `latest.yml` 作为真源」自本轮起只适用于 **High 档**。

先说清一个被「信任根不降级」直接决定的事实：**客户端永远不可能读到第三方 CDN 上的裸 `latest.yml`**——
它不在我们的签名信封里，验签就过不去。所以「支持 electron feed」的真实收益不是「直连 electron 服务器」，
而是这三条：① 现成的 `latest.yml` 可以成为 fenestra 清单的**输入**（迁移既有 electron 应用时不必手抄字段）；
② 字段语义对齐（`sha512`、多产物、`releaseNotes`、`latest-beta.yml` 命名），人和工具都更好读；
③ 渠道文件命名可复用。

由此，方言的落点选择：

- **发布链侧**（Python，`scripts/gen_release_manifest.py`）：接受 `--from-latest-yml <path>`，用 PyYAML 读入 electron feed，
  把 `version`/`files[]`/`sha512`/`size`/`releaseNotes` 映射进 fenestra payload，再走**既有**签名链（`tools/sign/src/main.cpp:79-88`）。
  输入是发布者自己仓库的文件＝可信来源，解析失败＝发布期报错，不进客户端。
- **客户端侧**：零新解析器。只增加**语义维度**——`UpdateInfo` 加摘要算法字段（`sha256` | `sha512`，含 base64/hex 编码差异），
  新 profile 认领 electron 方言的 `schema`/`product`（缝已现成：`manifest.h:73-83`）。
- 落地面（摘要维度要碰的点）：`manifest.h:39-47` 加字段＋`manifest.cpp:127-131` 的 64-hex 校验改为按算法分派＋
  `updater.cpp:72/112/136/184` 的哈希与比对＋新增 `sha512` 实现（与 `sha256.cpp` 同规格、自带向量用例）。
- **反向确认**：`fns-sign` 目前不写 `key_id`（`tools/sign/src/main.cpp:87-88`）。多密钥轮换要生效，方言轮里顺带把 `key_id` 也发出来。

> 若你要的其实是「客户端直接吃现成 .yml」，那与「信任根不降级」互斥，必须回到上一轮重开 Q「信任根」——本稿按不降级写。

### D4 · 断点续传：偏移由磁盘现算，校验门位置不动（倾向明确）

改动集中在三处，风险集中在一个认知点上。

- **契约放宽（两侧同步）**：把「sink 只在确认 200 后调用／非 200 零交付并回 status」改为「2xx（200/206）」，
  `updater/include/fns/updater/http.h:28-33` 与 `include/fns/kernel/http_transport.h:14-15` 两处文件头契约＋
  其钉住的测试（updater `http_stream_test`、kernel `http_commands_test`）一起改。`stream()` 已经回状态码，无需改签名。
- **`HttpClient` 需要请求头入口**：`get_stream(url, sink, stop)` → 增加可选 `headers`（或改收 `HttpRequest` 片段）。
  这是本轮唯一的**破坏性**接口面（默认参数可保源码兼容，但 Fake 实现要同步）。
- **半截件即状态**：`dest + ".tmp"` 改为 `<dest>.<目标摘要前 16 位>.partial`，`ios::trunc` 改 `ios::app`。
  命名按目标摘要键控是**必需**的，不是讲究——前缀只对「将完成到该摘要的那个产物」有效，
  跨版本或跨产物拼接半截件会得到一个必然 `HashMismatch` 的包，而按摘要命名让它根本无法被误用。
- **恢复流程**：以磁盘上 partial 的实际长度 N 为偏移（不信内存）→ 把 N 字节**重新灌入** `Sha256Stream` →
  发 `Range: bytes=N-` → 206 续传／200（服务器忽略 Range）则截断重来／416 视为已下满待校验 →
  末尾仍走既有 `SizeMismatch`→`HashMismatch`→`rename` 门（`updater.cpp:179-195`）。
- **失败要分两类**（这是最容易写错的地方）：**传输类**失败（Network/HttpStatus/取消）保留 partial 供下次续；
  **校验类**失败（Size/HashMismatch）**必须删** partial——否则一个坏前缀会永久续不上，变成静默的死循环。
  现有 `discard()` 把两类当一类处理（`updater.cpp:117-121`、`:155-166`、`:181`、`:186`），要拆开。
- **`max_attempts` 语义升级**：从「整包重下 N 次」变成「同一 partial 上续传 N 次」。收益＝弱网重试成本从 O(整包) 降到 O(差额)。
- **磁盘闸门**：partial 目录需要 TTL/LRU 清理（多版本残留是真实风险，且大件残留会撑爆体积类检查）。
- **安全边界**：续传**不削弱**校验——门在末尾，前缀被本地任何进程写坏都会在 `HashMismatch` 处失败并删除。
  新增的攻击面只有 `Content-Range` 解析（须校验 echo 的 start 与 N 相等；total 与清单 `size` 相等，`size==0` 时跳过），
  该解析器要进 fuzz 面。

### D5 · 资源层增量：文件级，不是字节级；前提是资源外置（**含一个前置裁定**）

「不需要补丁器」的具体形态＝**逐文件摘要清单**：签名的 payload 里给一组 `{path, sha256, size}`，
客户端比对本地资源树，只下载缺失/变更的文件。零新解码器、零重建器，每个文件自带校验，
降级路径就是「全量下」——这正是它比 blockmap 便宜一个数量级的原因。

- **前置裁定 Q3｜资源外置是不是一等交付形态**。今天默认交付是 `fns embed` 把资源嵌进二进制（`assets.gen.cpp`），
  对这类应用「资源层增量」会**退化为二进制差量**＝§1 明确不做的那件事。目录形态是现成的
  （`make_directory_asset_provider`／`asset_root`，`src/kernel/asset.cpp:265`、`src/kernel/runtime.cpp:138-143`），
  但要先把它升成推荐的交付形态（或至少给一条「资源目录在应用可写区」的官方姿势），WP-D 才有真实收益面。
  若裁定「不升」，WP-D 应当**挂起**，只保留 WP-C 的多产物结构。
- **多产物是共同底座**：今天每平台单 `url`＋单 `sha256`（`gen_release_manifest.py:156-164`）。
  资源包、以及 D3 的 `files[]`，都需要 `UpdateInfo.artifacts[]`（`role = package | resources`＋各自 url/摘要/大小）。
  所以 **WP-C 先行、WP-D 复用**，不要各做一套。
- **落地策略**：新增资源目录 `ApplyStrategy`，复用绿色包既有的 `.new`/`.old` 整树替换纪律（`apply.h:31-33`），
  不改任何既有策略行为。
- **生效时机**：目录 provider 每次 `load()` 读盘，交换后下次读取即新版；但**已加载页面需重载**，
  且 webview 资源缓存与 CSP 口径要实测确认（不能假定「换完目录就全生效」）。
- **兼容闸门**：资源包必须声明兼容的应用/框架版本区间。安全上它仍被 `release_seq` 管住，
  但功能上「新二进制＋旧资源」或反之会白屏，这属于可用性缺陷，要有拒绝档而不是硬装。
- **收益边界**：只有「资源体积 ≫ 二进制体积」的应用划算；逐文件清单会让小文件多的应用请求数上升，
  所以 MVP 只做「变更文件集合一次打包」还是「逐文件请求」需要按 mdpad 的真实资源构成测一遍再定。

### D6 · 验证分级：新能力一律从「未验证」起账

沿用能力矩阵的词表（在用／部分用／未用／未验证；`docs/capability-matrix.md:73-76`），
本稿四条能力落地后**先记「有实现＋单测，无真机验收」**，逐条补真机才升档。已知缺口：

- Windows `apply_update` 的真机证据目前只在 macOS（`docs/capability-matrix.md:209`）；服务层的退出安装路径**三平台都要真机**，
  Windows 那条尤其要看 `ApplyThenExit` 与 NSIS 静默装的先后。
- 续传必须有**能红**的用例：206 正常续、服务器忽略 Range 回 200 全量、坏前缀 → `HashMismatch` 且 partial 被删、
  416 边界；每条都要变异锚（把 `ios::app` 改回 `trunc`、把 416 当错误，必须红）。
- `sha512` 与方言 profile：先证「取值通道非空」再写断言（避免永绿），并留一条「签名不匹配时 profile 不被调用」的反向锚
  ——这是 `manifest.h:68-72` 顺序纪律的既有判据，新 profile 不得例外。

## 4. 兼容影响面（动之前要知道谁会疼）

- **mdpad**（在用）：`src/commands.cpp:70-124` 走 `check_now → download_now → apply_update → relaunch`，
  真机端到端 0.1.0→0.2.0 PASS（DOGFOODING #18）。D4 的 `HttpClient` 签名变化会波及它的 Fake 注入面；
  D2 服务层对它是**可选迁移**，不是破坏。
- **mote**：Fenestra 外壳桥接**仅存在于未提交工作树**（`docs/capability-matrix.md:210`，无提交、无真机记录）。
  本轮不为其改设计，但也不能假定它已存在。
- **xiaotu-inventory**：自研更新链＋Sparkle（`docs/capability-matrix.md:208`），不受影响。
- **文档面四处必须同批改写**，否则 README 与代码互相打脸：`README.zh-cn.md:534-684`（「不包含自动轮询」这句是现在的契约）、
  `docs/api.md:558+`、`docs/capability-matrix.md:187-210` 及其英文对偶 `docs/en/capability-matrix.md:213`
  （受 `scripts/check_docs_i18n_parity.py` 约束：中英 include 序列与 H2 节数须相等）、`docs/external-events.md` §13。
- **闸门**：新 TU 受 500 行门约束（`scripts/check_line_limit.py:14`）——服务层与续传要一开始就按 TU 拆，
  不要事后加抑制；默认构建体积门（`scripts/check_binary_size.py`）因 `FENESTRA_ENABLE_UPDATER=OFF` 不受影响。

## 5. 工包分解（建议 6 个 issue，按此序）

| WP | 内容 | 依赖 | 收口判据要点 |
| --- | --- | --- | --- |
| **WP-A** | 断点续传（2xx 契约两侧＋`headers` 入口＋`.partial` 键控＋失败分两类＋TTL 清理） | 无 | 四条续传用例＋对应变异锚；`Content-Range` 解析进 fuzz；既有 `cli_`/updater 全量回绿 |
| **WP-B** | `latest.yml` 方言（发布链 `--from-latest-yml`＋客户端 `sha512` 摘要维度＋方言 profile＋`fns-sign` 补 `key_id`） | 无（与 A 并行） | 同一份 electron feed 经发布链产出可验签清单；顺序纪律反向锚仍红在签名上 |
| **WP-C** | 多产物 payload（`artifacts[]`＋`role`，schema 2 或 profile 扩展） | B（共用字段面） | 单产物旧清单在新技术下行为不变（向后兼容用例）；缺 role 条目＝`InvalidManifest` |
| **WP-D** | 资源层文件级增量（逐文件摘要清单＋资源目录 `ApplyStrategy`＋兼容区间闸门） | C＋**Q3 裁定** | 只下变更文件的字节数断言；全量降级路径；资源/二进制版本不匹配拒绝安装 |
| **WP-E** | `UpdaterService`（状态机＋轮询＋静默下载＋退出安装两档） | A（复用续传）；不依赖 B/C/D | 默认不轮询；单飞；`pre_apply` 透传；游标幂等用例；三平台真机各一档记录 |
| **WP-F** | 文档与能力矩阵收口（README/api/能力矩阵中英对偶/external-events） | A–E | parity 门绿；「不包含自动轮询」改写为新契约；每条新能力按 D6 起账 |

拆 issue 的纪律：一个 WP 一个 issue，跨仓影响（mdpad 迁移）另立跟踪 issue 只放指针不复制正文；
发布/tag 相关判据一律不进上述 issue（等明示词）。

## 6. 待你裁的三点

1. **Q1（D2）安装落在哪一刻**，三选一（本稿不替你定默认）：
   a) `ApplyThenExit`——用户点退出才装，装完正常退出；
   b) `Relaunch`——装完直接重启（把"退出"变"重启"，且需宿主注入单实例让位）；
   c) **`DeferredAtStartup`**——退出路径一行安装代码都不做，包留在本地，下次启动早期补装后重启一次。
   c 的代价是"多一次重启"，收益是绕开上面两条平台硬约束（Linux 来不及装、`quit_guard` 双框），
   也是 relayup/Squirrel 一类实际采用的姿势。若你选 c，D2 的 `on_app_quit_requested()` 只负责"触发下载"，不负责"触发安装"。
2. **Q3（D5）资源外置是否升为一等交付形态**：不升则 WP-D 挂起，只保留 WP-C 的多产物结构。
3. **D3 的边界确认**：本轮「支持 electron feed」＝发布链能吃 `latest.yml` ＋客户端对齐字段语义，
   **不**＝客户端直连第三方 electron CDN。若你要的是后者，得回「信任根」那格重裁。

---

## 勘误（2026-12-07 · WP-0/WP-1 落笔后追加，正文原件不改写）

1. **本稿全部 `updater/…` 与 `fns/updater/…` 行号锚已失效**：`updater/` 目录改名为
   `updater-back/`（提交 `654efc2` 之后的改名笔），头文件迁为 `fns/updater_back/*.h`，
   命名空间 `fns::updater` → `fns::updater_back`，target `fns_updater` → `fns_updater_back`，
   门 `FENESTRA_ENABLE_UPDATER` → `FENESTRA_ENABLE_UPDATER_BACK`（旧档默认 OFF）。
   原名 `FENESTRA_ENABLE_UPDATER`／`fns_updater`／`fns::updater` 由重建中的 v2 模块占用。
2. **Ed25519 与测试桩已中立化**：TweetNaCl 与签名头不在 `updater/` 内，而在
   `crypto/third_party/tweetnacl/`、`crypto/include/fns/crypto/signature.h`（命名空间
   `fns::crypto`）；环回 HTTP 服务桩在 `tests/support/local_http_server.*`（命名空间
   `fns_test_support`）。本稿第 2 节表内「TweetNaCl 另在 `updater/third_party/tweetnacl`」
   一句按此读。
3. **第 6 节三点已由用户裁定**（2026-12-07，见 `docs/updater-v2-rebuild-plan.md` §11.1）：
   Q1＝`DeferredAtStartup` 为默认，`ImmediateOnQuit`／`RelaunchNow` 保留为可选并按平台写明差异；
   Q3＝开新谱系（v2 清单，不复用 v1 名字）；D3 边界按本稿第 6.3 条的收窄口径成立。
   另 Q2＝首轮轮询与自动下载默认关，Q4＝旧档 12 项测试只在 windows build-pack 跑一档，
   外加 nightly／dispatch 全跑入口（`.github/workflows/updater-back-nightly.yml`）。
4. **发布链已切 v2（2026-12-07 · WP-6，dated 追加）**：清单从「每平台一份 `manifest-<platform>.json`」
   改为**单份 `manifest-feed.json`**（`files[]` 覆盖三平台×双形态，顺序＝客户端选择顺序），
   `gen_release_manifest.py` 只出 schema 2，`fns-sign` 只依赖 v2 模块（旧信封／base64 分支已删）；
   CI 口径＝v2 进 unix／macos 常规矩阵，windows `build-pack` 双开同树跑，nightly 改为
   **只开 `FENESTRA_ENABLE_UPDATER_BACK`**（证「回退姿势单门可用」，故该档不再注册 `cli_release_exec`）。
   本稿第 3 节 D3「YAML 只出现在发布链一侧」的落点＝`gen_release_manifest.py --from-latest-yml`。
   旧档用例数按平台不同（mac 实测 BACK 单开比默认多 11 例，Windows 另有 `relaunch_win_back`）。

> **dated 锚点校正（2026-12-08 00:05 · 主线）**：本稿 `:24`／`:40`／`:41`／`:42` 四行引的 `updater/include/fns/updater/updater.h@654efc2:76-78`、裸 `updater.h:77-78`／`:89-98`、`updater/src/updater.cpp@654efc2:104-121`／`:154-166` 都是**v1 搬家前的路径**——号对、树错：v1 现为 `updater-back/include/fns/updater_back/updater.h` 与 `updater-back/src/updater.cpp`（同区间逐字命中），而 v2 同名件分别只有 56／166 行（头那格已越界，源那格界内错树）。本稿正文按「历史正文不改写」保留原样；逐格现读映射与被排除的假阳性见 `docs/updater-electron-comparison.md` §12 末段 dated 块。
