# fs 写侧守卫与读侧基线设计（fenestra#19 / DOGFOODING 残差⑥）

> 状态：**设计稿，待批准**（先设计后实现；本文件批准前不动实现代码）。
> 来源：[fenestra#19](https://github.com/LinYuwei82/fenestra/issues/19)。行号锚点已对本会话读到的 main `6eb56f3` 源码逐条复核；mdpad 侧事实经 issue 正文转引（建账时对 mdpad main 复核过），本稿不重复核。
> 行文与阶段拆解体例对齐 `docs/updater-win-apply.md`。

## 1. 目标与边界

**目标**：让框架具备「覆盖守卫」的最小闭环——`fs.read` 下发基线（mtime），`fs.write` / `fs.write_atomic` 支持框架内前置校验（存在性策略＋乐观并发），不匹配即回**可辨识的冲突错误**且不落盘；不带守卫参数时行为与今日逐字节一致。C1（外部修改被静默覆盖）与 C3（截断写坏文档，消费侧改用 `fs.write_atomic` 即闭环）的框架前置由此补齐。

**设计口径一句话**：读侧加一个 `mtime` 字段，写侧加三个可选守卫字段，闸门在框架内、开文件之前；冲突独立错误码，默认口径不动。

**边界（不做）**：

- 不改默认行为：不带守卫参数＝无条件覆盖（legacy），是否翻默认是独立决策（发布链开关默认 legacy 的既有纪律）。
- 不做 `expect_sha256` 内容级基线（裁决点 3，本账建议不进）。
- 不做跨命令事务/文件锁：守卫是**尽力而为的乐观并发**，校验点与写点之间仍有毫秒级窗口（见 §4.4 披露口径）。
- 不加未知 payload 字段的拒绝校验：今日 `fs.write` 忽略多余字段，突然拒绝会破坏回归锚；拼写风险由文档与绑定层承担（见 §7 绑定注意）。
- 不做 `fs.watch`／文件监视（框架尚无推送通道，issue 修法 6 已排除影子/临时副本方案 D）。
- 不改 mdpad：消费侧接线与真机判据是 WP3，落 mdpad 仓独立账（issue 判据已写明证据去向）。

## 2. 现状盘点（证据，本会话对 main `6eb56f3` 复核）

| 事实 | 锚点 |
| ---- | ---- |
| `fs_write` 无条件截断覆盖：payload 只取 `path`/`content`，`ofstream(binary\|trunc)` 直接开，返回仅 `{path,size}` | `src/kernel/fs_commands_io.cpp:204-250`（trunc :235，返回 :248-249） |
| `fs_read` 返回 `{path,size,content}`，无 mtime/etag；已有 `fs::status` 调用可复用 | `fs_commands_io.cpp:170-202`（拼接 :198-200） |
| `fs_write_atomic` 临时文件＋rename、任一步失败清理且目标字节不变——C3 能力已在主干 | `fs_commands_io.cpp:347-401`；`docs/api.md:383` |
| mtime 口径已有平台函数（Windows `GetFileAttributesExW`、POSIX `st_mtim`，失败回 0），但藏在 `fs_commands.cpp` 匿名 namespace，仅 `fs.stat` 用 | `src/kernel/fs_commands.cpp:77-105`（fs.stat 消费 :150-155） |
| 错误码枚举无冲突位：`Status` 七项（Ok/NotSupported/InvalidArgument/NotFound/Forbidden/WrongThread/Failed） | `include/fns/kernel/status.h:10-18` |
| 错误码链路四处消费码名字符串：宿主回传映射（未知码折叠 `Failed`）、前端注入脚本注释枚举、TS 类型联合、文档 | `src/kernel/plugin_host_internal.h:29-35`；`include/fns/frontend/ipc_client.h:142-147`；`packages/fenestra-client/index.d.ts:11-20`；`docs/api.md:343`、`:483`、`docs/migration.md:113` |
| 串行许可按命令名隔离，`fs.stat`→`fs.write` 两步不构成保护（api.md 已明写，本稿引用不推翻） | `docs/api.md:406`；`src/kernel/fs_commands.cpp@5db2bfe:210` |
| `fs.write_atomic` 无任何应用使用、无真机验证 | `docs/capability-matrix.md:114` |
| 测试贴线：`tests/fs_commands_test.cpp` 已 498 行（≤500 闸门，超限优先拆文件不豁免） | `CONTRIBUTING.md:38`；拆文件先例 `CMakeLists.txt:135`、`:674` |

## 3. 方案一：读侧基线下发（`fs.read` 回传 mtime）

1. `fs_read` 输出改为 `{path, size, mtime, content}`，新增 `mtime` 为 Unix 毫秒，语义与 `fs.stat.mtime` 完全同源（含读失败回 0）。
2. 平台函数 `file_mtime_ms` 从 `fs_commands.cpp` 匿名 namespace **上收到 `fs_commands_io.h/.cpp`**（`fs_detail` 命名空间），`fs.stat` 与 `fs.read` 共用一份实现。行数影响：`fs_commands_io.cpp` 403→约 435 行，仍 ≤500。
3. 兼容性：纯增量 JSON 字段，前端 `JSON.parse` 消费方无感；`fs.stat` 输出不变。回归钉子按「写侧逐字节一致＋读侧既有字段不变」表述（§6）。
4. `content` 仍排在最后（今日拼接顺序不动），新字段插在 `size` 与 `content` 之间，避免任何按前缀断言的既有测试抖动。

## 4. 方案二：写侧守卫（`fs.write` / `fs.write_atomic`）

### 4.1 payload 字段（命名待定＝裁决点 2）

| 字段 | 类型/取值 | 缺省 | 语义 |
| ---- | ---- | ---- | ---- |
| `if_exists` | 字符串 `"overwrite"` \| `"fail"` | `overwrite` | `fail` 且目标已存在 → 拒绝，不写 |
| `expect_mtime` | 整数（Unix 毫秒） | 不带 | 实时 mtime 与之不等（含目标不存在）→ 拒绝，不写 |
| `expect_size` | 整数（字节） | 不带 | 实时 size 与之不等（含目标不存在）→ 拒绝，不写 |

- 任一带出即激活守卫；同带多个按 **AND** 判定（全部相等才放行）。
- 值非法（`if_exists` 非两枚举、`expect_*` 非整数或负数）→ `InvalidArgument`（detail 指可取值），**不是**冲突。

### 4.2 判定顺序钉死（守卫在文件系统变更之前）

JSON 合法 → 必填字段与守卫字段类型（InvalidArgument）→ `resolve_path` 白名单（Forbidden）→ 写入字节上限（InvalidArgument）→ **守卫前置校验**（Conflict/Failed）→ 落盘。既有顺序不动，只在末两步之间插入闸门；`fs.write` 在 `create_directories` 与 `ofstream` 之前判（避免守卫拒绝时顺手建出父目录）。

### 4.3 校验实现与失败口径

- 读取实时态用 `fs::status`：目标不存在（`exists=false`）时 `if_exists=fail` 放行、`expect_*` 一律判冲突（detail 注明「文件已不存在」）。
- 状态**读不出**（ec 非零且非「不存在」，如权限）→ `Failed`（detail：无法确认文件状态、未写入），不折叠成 Conflict，与「没权限/磁盘满」分流口径一致。
- 冲突返回 `Status::Conflict`（§5），detail 三要素齐备：实际观测（`exists/size/mtime` 实测值）＋请求期望（带的守卫值）＋改法（重新 `fs.read` 取新基线，向用户提示冲突后决定覆盖或合并）。
- `fs_write_atomic` 守卫点＝入口一次（临时文件写之前）。rename 前不再二查：入口与 rename 间隔仅微秒级，二查收益不抵实现与披露复杂度；该窗口如实写进 §4.4。

### 4.4 披露口径（文档必写）

守卫是**乐观并发检查，不是锁**：校验通过后到写入点之间外部程序仍可改动文件；`expect_mtime` 精度受文件系统时间戳粒度限制（FAT 系秒级），同秒同尺寸的极端改动可漏检。消费侧提示文案应写「可能已被外部修改」而非「已被修改」；需要更强保证的场景属于未来 `expect_sha256`/锁语义（裁决点 3），本稿不扩。

### 4.5 落点与 500 行闸门

守卫参数解析＋前置校验独立成 `src/kernel/fs_commands_guard.{h,cpp}`（预计 <150 行），`fs_write`/`fs_write_atomic` 各加一处调用（约 10 行）；`fs_commands_io.cpp` 保持 440 行内、守卫语义可单测。命名空间沿用 `fs_detail`。

## 5. 方案三：冲突错误码 `Status::Conflict`（码名＝裁决点 1）

新增独立状态码并走全链路，各点同步：

| 触点 | 改动 |
| ---- | ---- |
| `include/fns/kernel/status.h:10-18/:21-39` | 枚举追加 `Conflict`＋`status_name` 返回 `"conflict"`（实现勘正 2026-12-04：`Conflict` **追加在 `Failed` 之后**而非之前——枚举无聚合初始化诉求，保持既有全部序号稳定更安全） |
| `src/kernel/plugin_host_internal.h:29-35` | `status_from_error_code` 识别 `"conflict"` |
| `include/fns/frontend/ipc_client.h:142-147` | 注释枚举加 `conflict`（走通用 `Error`+code 路径，无特殊映射，实现零改动） |
| `packages/fenestra-client/index.d.ts:11-20` | `FenestraErrorCode` 联合加 `"conflict"` |
| `docs/api.md:343/:483`、`docs/migration.md:113`、`packages/fenestra-client/README.md:48` | 错误码列表补 `conflict` |

注意：`conflict` 对旧前端表现为带 `code` 的普通 `Error`（`errorFor` 通用分支），无兼容破坏。

## 6. 默认口径与回归钉子

- **不带守卫参数＝今日行为逐字节一致**：`fs.write` / `fs.write_atomic` 的打开模式、文件系统变更序列、返回 JSON 文本全部不变——契约测试对不带守卫的两条命令断言精确输出串（沿用 `tests/fs_commands_test.cpp` 既有断言即绿，不放宽）。
- `fs.read` 唯一变化＝新增 `mtime` 字段；既有 `{path,size,content}` 三字段值与顺序不变。
- 翻默认（无参数即守卫）不在本账；`FsOptions` 不加全局开关字段（避免「框架隐式改写语义」的第二决策面）。

## 7. 绑定与消费面注意

- `fns gen bindings` 对 fs 命令的出码只透传 payload 字符串，守卫字段是 JSON 内约定，绑定产物无结构变化；类型安全靠文档＋消费侧自律（如 mdpad `frontend/src/bindings` 层自选封装 `{if_exists?, expect_mtime?, expect_size?}` 入参）。
- `mdpad`「另存为」现有 `fs.stat` 自查覆盖确认（issue 转引 main.ts:373-393）接线后可退役为 `if_exists:"fail"`＋冲突分流——属 WP3 范围，本仓不代改。

## 8. 测试方案

新独立文件 `tests/fs_write_guard_test.cpp`（现测试 498 行贴线，500 闸门按先例拆文件并在 `CMakeLists.txt` 注释注明原因）＋`fs_commands_test.cpp` 原样回归。用例清单：

1. **回归锚**：不带守卫时 `fs.write`/`fs.write_atomic` 返回串与既有逐字节一致、`fs.read` 既有字段不变且含 `mtime`。
2. `if_exists:"fail"` 命中已存在 → `Conflict`，目标字节不变、无临时残留；不存在时放行创建。
3. `expect_mtime` 过期（外部 `ofstream` 追加后再写）→ `Conflict`＋detail 含实测值三要素。
4. `expect_size` 过期 → `Conflict`。
5. 守卫字段值非法 → `InvalidArgument`（与冲突分流断言）。
6. 目标不存在＋`expect_mtime` → `Conflict`（detail 注明不存在）。
7. `fs.write_atomic` 守卫拒绝路径：不落临时文件、不产生 `.fns-tmp-*` 残留（目录枚举断言）。
8. 判定顺序钉：越界路径＋过期守卫 → `Forbidden` 优先（守卫不但白名单越权）。
9. mtime 断言只测单调关系（改动后 mtime ≥ 原值、基线回传可用），**不测亚粒度精度**——避免 FAT 类环境假红；三平台各自跑 ctest 后如实分档。

**变异检查（沿用 fenestra#13 `get_stream` 手法）**：实现轮临时摘掉守卫闸门（跳过 precheck），全套必红；变异验证记录写进当轮 `docs/evidence/`，变异形态不入库。

## 9. 文档同步（docs 笔）

- `docs/api.md`：fs 段线格式（:380）补守卫字段与 `mtime`；新增「写侧守卫」小节（语义＋§4.4 披露）；:406 串行段追加「守卫同样不构成锁，仅消除应用侧两步 TOCTOU」；:343/:483 错误码列表补 `conflict`。
- `docs/capability-matrix.md`：守卫语义行更新；「fs.write_atomic 无应用使用」行待 WP3 mdpad 接线后翻。
- `docs/troubleshooting.md`：新增条目——前端收到 `conflict` 的分流建议（重读基线→冲突 UI→用户决定），并明写「应用侧 `fs.stat`→`fs.write` 两步不构成保护」。
- `docs/migration.md`、`packages/fenestra-client/README.md`、`include/fns/kernel/fs_commands.h` 头注释块（payload 表）同步。

## 10. 工作包拆分与判据映射

| WP | 内容 | 落笔 |
| ---- | ---- | ---- |
| WP1 | fenestra 代码：status.h＋guard 文件＋read/write/atomic 接线＋`tests/fs_write_guard_test.cpp`＋CMake 注册 | fenestra 一笔 code（测试同笔） |
| WP2 | fenestra 文档：§9 全部 | fenestra 一笔 docs，分笔纪律 |
| WP3 | mdpad 消费侧：显式保存改 `fs.write_atomic`＋`expect_mtime`（基线存自 `fs.read`）、另存为改 `if_exists:"fail"`、冲突提示 UI；真机判据 C1（外部改动→不再静默覆盖）与 C3（写盘中途 kill→原文件字节完整、无截断、无临时残留）；证据入 mdpad `docs/evidence/`，DOGFOODING 残差⑥行指针回填 | mdpad 仓，code/docs 分笔；三平台真机各自分档，未跑如实标未验证 |

issue 判据 → 映射：契约测试/变异→WP1；「不带守卫逐字节一致」→WP1 用例 1；「冲突可辨识」→WP1 用例 2-5＋§5 链路；消费侧真机→WP3；三平台分档→WP1（ctest 面）＋WP3（真机面）。

## 11. 裁决点（批准前需用户裁定）

1. **错误码名**：`conflict`（建议，语义宽、HTTP 409 类比）vs `precondition_failed`（HTTP 412，更贴乐观并发）。
2. **守卫参数名**：`if_exists` / `expect_mtime` / `expect_size`（建议按此）；备选 etag 统一串（不推荐：引入新格式约定且无服务端类比）。
3. **`expect_sha256` 是否进本账**：建议**不进**（§4.4 已披露 mtime 粒度极限，sha256 需框架整读比对，属下一增强）。
4. **`fs.read` 的 `mtime` 常发 vs opt-in**：建议**常发**（纯增量字段、无兼容成本，opt-in 反而制造「忘了带参数」的新坑）。

> **dated 锚点校正（2026-12-08 00:05 · 主线）**：`:32` 的 `src/kernel/fs_commands.cpp@5db2bfe:210` 现应读作同文件 `:170`（`descriptor.serial = true;  // 同名串行`）——239→199 行由拆分笔 `7c14921`（超 500 行按职责组拆）造成，语义未变。同类锚点全表见 `docs/updater-electron-comparison.md` §12 末段 dated 块。
>
> **dated 归因勘正（2026-12-08 00:59 · 主线）**：上行「239→199 由拆分笔 `7c14921` 造成」现读不成立。实测链＝`7c14921`（12-04 07:21）把该件 615→239 行、拆完 `descriptor.serial = true` 恰在 :210＝**该行号零位移**；真正挪它的是 **`19976c6`**（12-04 19:00，#19 WP1 写侧守卫落面，239→199 ⇒ serial 现 :170）。三笔祖先性用 `merge-base --is-ancestor` 逐对实测；`@5db2bfe`（18:46，239 行／serial :210）那棵树里本锚是**写下即现值**，不是旧锚。逐格行长与判例见 `docs/updater-electron-comparison.md` §12「dated 接门前置落地」块。本稿正文与上行旧叙述均不改写。
