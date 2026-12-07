# 外部事件统一入口设计（深链接 / 文件打开 / 二次实例参数）

> 对应 fenestra issue **#6**（WP4，吸收 DOGFOODING #14 剩余 / #15 / #16 与路线图第 9 项）。
> 状态：**Phase A 已实施（2026-12-04，§3–§5 统一模型/管线/pending/classify；验证分档见 §12）；Phase B 已实施（§13 设计→§14 落地，POSIX+Windows 框架级已自动验证，mdpad macOS 应用级 2026-12-04 于 219 真机验收通过）；Phase C 未实施**。能力矩阵在对应阶段真机验收落地前保持真实表述，不得提前写"已支持"。
> 勘查基线：main `8799f2c`（2026-12-04），所有 file:line 证据按此版本。

## 1. 目标与边界

**目标**

1. 三条外部事件链路（深链接 / 文件打开 / 二次实例参数转发）收敛到一个统一模型与一条发布管线：来源 → 归一化 `ExternalEvent` → pending 缓冲（页面就绪前）→ 定向投递（#26 焦点语义）。
2. 修复"事件到不了前端"（#16）与语义不一致：投递范围、目标窗口选择、冷启动补齐三者按链路各写各的现状统一。
3. Windows/Linux 运行期"双击已关联文档 / 深链接唤起"在**已有运行实例**时，事件必须能到达目标窗口且不依赖应用自解析 argv（#14 剩余 / #15）。
4. 与重启生命周期同盘规划：`relaunch` 的 argv 丢失与"重启前保存/确认"缺口（#19 收口点名）一并给出设计（§7）。

**非目标 / 边界**

- macOS odoc 链路已结案（`enable_file_open_events` + delegate 回执），不改行为，只改内部发布路径归一。
- Windows/Linux **原生运行期推送通道**（`WM_COPYDATA` / Shell first-instance / D-Bus Activate）本期不做，列为 Phase C 评估项（§6.3）。§5 的"主实例意图识别"方案已能满足三条真机路径判据，先验证再决定是否值得上原生通道——避免为假设需求引入跨进程协议改造。
- 前端事件契约（主题名、payload 形状）**不破坏**：`deep_link.opened` 仍是原始 URL 裸串，`file.opened` / `instance.forwarded` 仍是 JSON 字符串数组；本设计只收敛内核内部发布路径，不发明新前端事件格式。
- 对下游（mdpad / mote）的既有 API 保持兼容，废弃节奏走 `[[deprecated]]` + 守卫脚本惯例。

## 2. 现状盘点（证据）

| 链路 | macOS | Windows | Linux |
| --- | --- | --- | --- |
| 运行期深链接 | 原生：`kAEGetURL` target（`cocoa_deeplink.mm:131-165`）→ `deep_link.opened`（`instance_runtime.cpp:75`） | `install_deep_link_handler` 基类默认 `NotSupported`（`platform.h:190-193`）；仅二次启动 argv 转发兜底 | 同 Windows |
| 运行期文件打开 | 原生：`application:openFiles:` delegate + `replyToOpenOrPrint` 回执（`cocoa_deeplink.mm:91-127,113`）→ `file.opened`（`instance_runtime.cpp:105`） | `install_file_open_handler` 默认 `NotSupported`（`platform.h:195-200`）；路径只混在转发 argv 里 | 同 Windows |
| 二次启动转发 | 三平台机制已闭环：POSIX 文件锁+UDS / Win32 互斥体+管道，帧 = u32 长度前缀 + NUL 分隔 argv 数组（`single_instance.cpp:36-66`，两平台共用） |  |  |

已确认的**语义不一致**（本设计的直接对象）：

1. **投递范围不一致**：`file.opened` / `instance.forwarded` 走定向投递 `deliver_topic_to_window(最近聚焦窗口)`（`instance_runtime.cpp:101-113`，选择逻辑 `external_open_target_window()` `:137-152`）；而运行期深链接走**全窗口广播** + 硬编码 `focus_window(0)`（`instance_runtime.cpp:72-75`），`publish_deep_links` 亦广播（`:154-163`）。多窗口下深链接会每窗一份，与 #26 建立的"最近聚焦窗口"纪律冲突。
2. **pending 缓冲只覆盖 documents**：`pending_documents_` 无界、无锁（`runtime.h:449-450`，读写点 `instance_runtime.cpp:89,99`），线程安全依赖"回调与取走都在主线程"的未强制约定；`deep_link.opened` / `instance.forwarded` 冷启动期间页面监听未注册即**静默丢失**（前端注入脚本无重放，`ipc_client.h:121,198-201`）。
3. **意图信息滞留在 argv 层**：转发帧结构本身已结构化（NUL 分隔数组），但主实例只对深链接做 scheme 识别（`deep_link_from_arguments`，`system.cpp:291-307`），**文档路径不识别**——Windows/Linux 应用收到 `instance.forwarded` 后要自己判断哪个参数是"要打开的文件"（#14 剩余 / #15 的直接根源）。
4. `relaunch` 用 `execl(exe, exe, NULL)` 重启，**原 argv 全部丢失**（`updater/src/apply.cpp:381-389`），Windows 直接 `return false`；重启前无任何框架级保存/确认钩子（`save_dirty_windows` 仅接 quit_guard 路径，`runtime_window.cpp:227,369,397`）。

## 3. 统一模型：ExternalEvent

内核内部类型（`include/fns/kernel/external_event.h`，新文件），不暴露给前端：

```cpp
namespace fns::kernel {

enum class ExternalEventKind { DeepLink, FileOpen, ArgvForward };
enum class ExternalEventSource { NativeHandler, StartupArgs, InstanceChannel };

struct ExternalEvent {
    ExternalEventKind kind = ExternalEventKind::ArgvForward;
    // DeepLink：单条 URL；FileOpen：绝对路径列表；ArgvForward：完整参数数组。
    std::vector<std::string> payload;
    ExternalEventSource source = ExternalEventSource::StartupArgs;
};

}  // namespace fns::kernel
```

**统一发布管线**（`Runtime` 私有方法，取代散点直发）：

```
publish_external_event(ExternalEvent)
  ├─ 目标选择：external_open_target_window()（三链路统一；deep link 现状的 focus_window(0)/广播在此终结）
  ├─ 投递：activate_on_forward 时激活目标窗口；deliver_topic_to_window(target, topic, payload)
  │        topic/payload 形状 = 现有前端契约不变（§1 非目标）
  └─ pending：见 §4，按 kind 入缓冲（仅冷启动窗口未就绪期间）
```

`EventBus` 每事件仍恰 publish 一次（保持 `deliver_topic_to_window` 既有语义，越界退化行为不变）。

**意图识别（#15 的核心修复，主实例侧完成）**：

```
classify_instance_forward(args) -> std::vector<ExternalEvent>
  ├─ 深链接：arg 命中 deep_link_scheme → ExternalEvent{DeepLink}（现 publish_deep_links 逻辑迁入）
  ├─ 文件打开：arg 为绝对路径且扩展名 ∈ RuntimeConfig 新增
  │             `openable_extensions`（小写、无点，由应用声明，与
  │             Windows 文件关联注册清单同源）→ ExternalEvent{FileOpen}
  └─ 兜底：整体仍发 instance.forwarded（现有契约保留，应用可自行解析）
```

`file.opened` 的**跨平台语义就此成立**：Windows/Linux 双击关联文档 → 从实例 `exit 0` 前已把含路径的 `startup_args` 投进管道 → 主实例 classify 出 `FileOpen` → 定向投递 `file.opened`。应用不再自解析 argv；平台差异只剩"macOS 走原生 odoc、Win/Linux 走转发 + 识别"，发布与投递段完全同源。Phase C 的原生通道（若有）只是把"来源"从 `InstanceChannel` 换成 `NativeHandler`，模型不动。

**深链接投递统一**：macOS 运行期 `kAEGetURL` 回调与 `publish_deep_links` 都改走 `publish_external_event`；多窗口下从"每窗一份"变为"最近聚焦一份"。此为**行为变更**，评审重点①（`event_forwarding_test` 相应断言重写）。

## 4. pending 队列泛化

`PendingExternalEvents`（`Runtime` 成员）替代 `pending_documents_`：

- 结构：`std::map<ExternalEventKind, std::deque<std::vector<std::string>>>` + 每 kind 独立 `drained` 标志，`std::mutex` 保护——消除现状"无锁 + 未强制主线程"的约定依赖。
- **有界**：每 kind 上限 32 事件（深链接/文件打开按条计，`ArgvForward` 按批计）；溢出丢最旧并 `log_warn("external.pending_overflow", kind+dropped)`，不静默。
- 入队条件与现状 documents 同口径：**页面就绪前**（`drained` 未置位）的事件既照常投递也入缓冲；`drained` 置位后只投递不入缓冲——保持"取走之后不重复打开"的既有语义。该口径的已知代价（有意继承）：监听已注册但尚未 take 的窗口期内，事件会**既实时送达、又在 take 时重放一次**，同时消费实时事件与 pending 的应用需按 payload 幂等；泛化后此窗口对三个 kind 一致，`take_pending_external_events(nullopt)` 读后即清含 `ArgvForward`，从不被 take 的 kind 缓冲至上限只产生 `pending_overflow` 告警，不阻塞投递。行为由 §9 单测钉住。
- 消费 API：新增 `std::vector<ExternalEvent> take_pending_external_events(std::optional<ExternalEventKind> kind)`（nullopt = 全部）；`take_pending_documents()` 保留为实现 `FileOpen` 单项的兼容薄壳，内部置位同 kind 的 `drained`。cmdgen 侧应用可在启动命令里拉取，模式与 documents 相同。
- "页面就绪"判定沿用现状（应用显式调用 take 视为就绪），不引入前端握手——避免为假设需求加协议。评审重点②。
- `crash.recovered` 不在本管线内（无页面帧、 EventBus 直发 + "initialize 前订阅"文档约束已成立，`migration.md:127`），本设计**不动**它，仅在此声明边界。

## 5. 转发通道：本期不改帧格式

现状帧已是 `u32 长度 + NUL 分隔 argv 数组`（`single_instance_channel.h:14-24`，两平台共用，UTF-8 原样往返有回归用例，`single_instance_test.cpp:128-153`）。§3 的意图识别在主实例完成后：

- **从实例不改**：照旧转发 `startup_args`，无版本协商问题（旧主实例收新参数、新主实例收旧参数行为均不变）。
- **`instance.forwarded` 照发**：classify 派生 `DeepLink`/`FileOpen` 的同时，原始参数批仍以既有主题发布——下游（mote）现有消费代码零破坏。事件"恰一次"判据指**每个归一化事件**（deep_link/file.opened 各一份），`instance.forwarded` 是既有的"原始参数快照"主题，不计入重复；判据文档按此措辞，评审重点③。
- **下游预期迁移项（双开防线）**：mdpad 前端现在靠 `instance.forwarded` 自解析取文件（`frontend/src/main.ts` 的 `args.find(a !== "")` heuristic，§10.2 点名的反面教材）。Phase A classify 接通后，同一次双击会同时经定向 `file.opened` 与该 heuristic 两条路径触发打开——**mdpad 须在验收前删除 `instance.forwarded` 内的文件自解析**，只留 `file.opened` 一条消费路径。框架不发新契约、不代改应用；真机判据相应增加"**双击不双开**"（§9.2）。
- 1 MiB 帧上限、2 s 连接重试、`FD_CLOEXEC`/`SO_RCVTIMEO` 等既有纪律全部保留（relaunch 教训不回退）。

## 6. 跨平台能力矩阵与降级口径（目标态）

| 消息 × 平台 | macOS | Windows | Linux |
| --- | --- | --- | --- |
| 冷启动深链接 | 原生 → `deep_link.opened`（pending 补齐后为"必达"） | argv 转发不适用（本实例即首实例）→ `startup_args` classify，`initialize()` 内发布，**pending 补齐覆盖** | 同 Windows |
| 运行期深链接 | 原生 `kAEGetURL`，定向最近聚焦 | `enable_deep_link_events()` 保持 `NotSupported`（如实降级）；**双击唤起 → 从实例转发 → 主实例 classify → `deep_link.opened` 定向一份** | 同 Windows |
| 运行期文件打开 | 原生 odoc（已结案） | 双击关联文档 → 转发 → classify(`openable_extensions`) → `file.opened` 定向；原生通道 Phase C 评估 | 同 Windows（`.desktop` 拉起新进程场景同上） |
| 冷启动文档 | odoc 早投递 → pending（现状保留） | `startup_args` classify → pending 补齐 | 同 Windows |
| 二次实例 | 三平台既有机制，不变 |  |  |

矩阵每格在实现后按"已自动验证 / 真机验证 / 未验证"三档在 `capability-matrix.md` 落证据指针；`NotSupported` 返回值与文档表述在原生通道落地前**不得**改写为"支持"。

## 7. 重启生命周期同盘：relaunch argv 保留 + 重启前保存/确认

**7.1 relaunch 参数保留（Phase B）**

- `updater::relaunch(exe)` 现状丢 argv（`apply.cpp:387`）。改为 `relaunch(exe, argv)`：新增重载接受重启参数数组，旧单参重载走 `[[deprecated]]` 惯例；POSIX `execv` 传完整数组；调用方（应用）从 `RuntimeConfig::startup_args` 或自行持久化的"当前文档"取值传入。框架不自动记忆 argv——updater 与 kernel 解耦纪律不破。
- Windows `relaunch` 从 `return false` 补为真实现（`CreateProcessW` + 当前进程退出约定），细节 Phase B 设计稿补充；能力矩阵按平台如实分档。
- `FD_CLOEXEC` 教训保持：exec/新进程后锁不得被继承（现状已处理，回归用例守）。

**7.2 重启前保存/确认（Phase B，与 #6 外部事件同盘的"可取消/只能收尾"纪律）**

- updater 提供 `ApplyStrategy.pre_apply` 回调点（同步执行，返回 `bool` 决定是否继续 apply/relaunch）；框架**不**引入 kernel→updater 依赖。
- mdpad 的 `update_apply` 命令在应用侧组装：`pre_apply` 内调 `save_dirty_windows()`（未注册 save 回调返回 false，不得声称保存成功——沿用 quit_guard 同款口径）+ 需要用户确认时前端确认先行；等待用户属正常耗时 → 命令标注 `interactive = true`（#5 已交付能力）。
- 平台×消息口径写入文档与判据：Windows 若用户拒绝 UAC/替换失败，进程可能即刻终止——该路径**无法保证**保存完成，矩阵不得写"保证保存"；macOS exec 替换在同一进程内，保存时序可控；Linux 同 macOS 口径。**可取消确认 = 应用层 pre_apply 之前；进入 apply 之后 = 只能收尾**。

**7.3 DOGFOODING 残差点名**：mdpad `commands.cpp:225` 仍在调 deprecated 单参 `apply_update`（`:231` 为单参 `relaunch` 站点）——Phase B 交付时连带迁移，并让 `check_deprecated_apply.py` 收紧到该站点。

（2026-12-07 追记，更新器 v2 重建 WP-5）上句那半条修法作废：`scripts/check_deprecated_apply.py` 已按「不兼容＝删代码，不是留后门」整体删除——v2 模块里连单参重载都不存在，门已无对象可扫。mdpad 的两处站点仍是残项，归 `docs/updater-v2-rebuild-plan.md` 的 WP-8 下游清单；在此之前回退姿势＝开 `FENESTRA_ENABLE_UPDATER_BACK`（归档档保留 `[[deprecated]]` 标记与单参重载，`updater-back/include/fns/updater_back/apply.h:77-78`）。

## 8. 阶段拆解

| 阶段 | 内容 | 交付判据锚点 |
| --- | --- | --- |
| A（本设计主体） | `ExternalEvent` + 统一发布管线；classify（`openable_extensions`）；深链接定向统一；pending 泛化（锁 + 界 + 按 kind）；§6 矩阵与文档同步 | issue 判据第 1/2 条（三平台三路径真机、冷启动竞态用例） |
| B | relaunch 带参重载 + Windows 实现；`ApplyStrategy.pre_apply`；mdpad update_apply 迁移（含 flush 编排与 deprecated 摘除） | §7 判据（重启后文档/深链接恢复；重启前 dirty 不丢） |
| C（评估项，不承诺） | Windows 原生运行期通道（`WM_COPYDATA`/Shell first-instance）与 D-Bus Activate | 仅当 A 的真机验收暴露转发方案不可用（如从实例退出与主实例消费间的可观测竞态）才立项 |

阶段 A 内部改动顺序：管线归一（行为等价重构，测试先行）→ 深链接定向变更（显式断言改红再绿）→ pending 泛化 → classify 接通。

## 9. 测试与判据设计（对应 issue 判据）

1. **单测（无头可跑，进 ctest）**
   - `event_forwarding_test` 扩展：多窗口下深链接**只到最近聚焦窗口一份**（现状广播断言重写）；`file.opened` 经转发 classify 到达定向窗口；`instance.forwarded` 原始批仍恰一次。
   - 新用例（仿 `event_forwarding_test` 的 FakePlatform 风格）：**冷启动竞态**——监听前产生的 `deep_link.opened` / `file.opened` / 转发批经 `take_pending_external_events()` 补齐，取走后新事件不再入缓冲；pending 溢出 32 条丢最旧 + 告警日志；`openable_extensions` 空配置时不识别 FileOpen（不猜）。
   - `pending_documents_` 现无锁：新增跨线程用例（模拟 native 回调线程与 take 竞争，ASan/TSan 手跑一轮，惯例同 updater 流式测试）。
   - pending 重复窗口口径（§4）钉桩：监听注册后、take 前到达的事件**既实时送达又经 take 重放一次**——断言该预期行为而非当作缺陷；无人 take 的 kind 至 32 上限仅告警、不阻塞实时投递。
   - `relaunch(argv)`：POSIX 子进程 execv 后 argv 断言（`apply.cpp` 既有子进程模式）。
2. **真机（三平台各三条路径，进程数恒为 1、事件恰一次）**
   - macOS：`open -a <App> <file>` / `open <scheme://...>` + 双击 odoc；冷启动与运行期各一轮。
   - Windows 真机（H255，`192.168.2.200`，schtasks 落桌面会话惯例）：双击关联文档 ×（无实例/有实例）、`Start-Process` 带 URL；classify 接通后同场景断言**双击不双开**（前提：mdpad 已删 `instance.forwarded` 文件自解析，§5 下游迁移项）；结果按规则 13 先归档 `docs/evidence/external-events-<date>/` 再清理。
   - Debian13：xdg-open / 直接带参启动双场景。
   - 归档前 capability-matrix 验证层级只写实际达到的档位；Windows 无桌面会话时走 e2e_guard 77 跳过约定，真机轮必须落已登录 console 会话。
3. **回归护栏**：`single_instance_test`（帧协议、UTF-8 往返、forward 失败降级）与 §5 不改帧格式的前提绑定，若 Phase C 启动才允许动协议，届时另出设计增量。

## 10. 评审裁决记录（四问均已收口）

1. 深链接从"广播 + `focus_window(0)`"改为"定向最近聚焦"——**已裁决（2026-12-04）**：Phase A 实施。影响面排查：
   - **生产消费者：零。** mdpad（`src/`、`frontend/` 全库 grep `deep_link` 无命中）、mote（仅自研壳的 URL scheme 校验代码，不消费 fenestra 深链接事件）；capability-matrix 3.11 已记录三个应用均未设置 `deep_link_scheme`。
   - **EventBus 订阅者不受影响**：统一管线保持每事件恰 publish 一次，payload 仍是原始 URL；`runtime_test.cpp:295`、acceptance `main.cpp:393` 均走 EventBus，无需改动。
   - **页面帧断言改动面小**：`event_forwarding_test.cpp:152,169` 单窗计数断言在"最近聚焦=该窗"下数值不变；多窗口段现状未断言深链接双份到达，仅需新增定向用例。
   - **文档承诺仅一处**：`docs/api.md:131` 的"`deep_link.opened` 仍按原语义广播"需同笔改写。
   - 附带发现的第三处不一致：macOS **原生**深链接路径的窗口激活硬编码 `focus_window(0)`，不经 `activate_on_forward` 开关（转发/file-open 路径均受控）；统一后原生深链接一并纳入该开关语义。
   - 全窗口关闭时广播与定向都退化为"只 publish EventBus"，行为等价；pending 泛化（§4）恰好补上"重建窗口后取回"的缺口，两改动互相成就。
   - 结论：建议 Phase A 直接实施，无生产兼容包袱。
2. `openable_extensions` 的声明位置——**已裁决（2026-12-04）**：采用双源合并，`FileAssociation` 注册清单派生为主（防漂移），`RuntimeConfig.openable_extensions` 显式回退。证据支持：Windows 上 mdpad 正是经框架 `register_file_association` 声明 `.md`（`main.cpp:169-179`），派生源真实存在；Linux 侧注册 API 为 `NotSupported`（`file_association_test.cpp:116`），无注册动作可派生，显式配置是硬需求；macOS odoc 原生链路不依赖 classify，双源仅为运行期转发路径服务。合并规则：扩展名小写、去点、去重；两源皆空时**不识别** FileOpen（不猜），只发 `instance.forwarded`。
3. pending 上限与 drained 语义——**已裁决（2026-12-04）**：维持每 kind 32 条。mdpad 实际节奏核对：启动时 0 号窗一次性取走（`frontend/src/main.ts` 启动段 + `fs_take_opened_files` 包装 `take_pending_documents()`），运行期逐条 `queueOpen`，远低于上限。`take` 为"读后即清"（沿用 `std::exchange` 现状）：单消费者假设由"外部事件已定向单窗投递"保障，mdpad 前端"仅 0 号窗消费启动路径"的自制守卫在 Phase A 落地后可简化——文档标注为下游可优化项，不代改应用。
4. Windows `relaunch` 实现与 #10 的排期关系——**已裁决（2026-12-04）**：不并给 #10，留在本包 Phase B。理由：消费方现在就疼——mdpad `update.apply` 的 Windows 路径因 `relaunch` 返回 false 直接落 `IoError`（`commands.cpp:231-232`），这是运行时缺陷；#10 是发布链（`fns release` 一站式）域，与 updater apply 无共享代码，绑定排期只会拖累修复。#10 落地时在发布验证清单里引用本节口径即可。

## 11. 评审记录

1. **定稿评审（2026-12-04，对照 main `1bb913b`）**：§2/§5/§7/§10 全部 file:line 引用逐条复核，与代码零漂移（`8799f2c..1bb913b` 仅文档两笔，代码未动）。三处修订随定稿并入：
   - §7.3 行号更正：deprecated `apply_update` 站点为 mdpad `commands.cpp:225`（原误引 `:232`，该行是 relaunch 失败后的 IoError return）。
   - 新增**双开防线**（§5 下游迁移项 + §9.2 真机"双击不双开"断言）：classify 接通后 `file.opened` 与 mdpad `instance.forwarded` 自解析 heuristic 会对同一文件双路径触发，验收前必须摘除 heuristic。
   - §4 明确 pending **重复窗口口径**（监听注册后至 take 前事件既实时送达又重放，应用按 payload 幂等）并新增 §9.1 钉桩用例；补 `take(nullopt)` 含 `ArgvForward`、无人 take 的 kind 到限仅告警不阻投递。
2. §10.1–10.4 四问裁决维持原判，未因定稿评审改动。**下一步：按明示发话开工 Phase A（§8 内部顺序）。**

## 12. Phase A 实施记录（2026-12-04）

落地清单（与 §3–§5 一一对应）：

- `include/fns/kernel/external_event.h` + `src/kernel/external_event.cpp`：`ExternalEvent` 模型、`normalize_extension`、`ExternalEventPending`（每 kind 独立 deque + drained + mutex，上限 32 溢出丢最旧）。
- `Runtime::publish_external_event`（instance_runtime.cpp）：统一目标选择（`external_open_target_window`）、激活受 `activate_on_forward` 约束（原生深链接 `focus_window(0)` 硬编码与 file.opened 恒激活两处不一致就此终结）、pending 入缓冲、`deliver_topic_to_window` 定向投递；topic/payload 前端契约不变。
- `Runtime::classify_instance_forward`：深链接逐参数命中 scheme；绝对路径×扩展名合并清单（`registered_file_extensions()` 派生 ∪ `RuntimeConfig.openable_extensions`）识别 FileOpen；清单皆空不识别（不猜）。扩展名切分手工按分隔符处理，不经 `std::filesystem` 窄字符构造（#25 中文路径坑）。
- `file_association`：进程内登记清单（`registered_file_extensions()`，register 成功/dry_run 计划入表、unregister 移除，mutex 保护）。
- 冷启动 `initialize` 自带参数改走 `publish_startup_external_events()`（同管线，无 `instance.forwarded`）。macOS 加 `__APPLE__` 闸门：该来源的 `FileOpen` 不发布（AppKit 会把捆绑应用 argv 逐项合成 `application:openFile:`，冷启动文档以 odoc 原生链路为准，§5"现状保留"；真机 M1 证实双份投递后收口）。深链接与 `InstanceChannel` 转发来源不受闸门影响。
- `take_pending_documents()` 收为实现 `FileOpen` 单项的兼容薄壳；新增 `take_pending_external_events(kind?)`。

验证分档（规则：已自动验证/真机验证/未验证如实分档）：

| 判据 | 层级 | 证据 |
| --- | --- | --- |
| 单测：定向/classify/pending/上限/兼容壳/登记表 | 已自动验证 | `event_forwarding_test`（新增 A-2/A-3/A-4 场景）+ `file_association_test::check_registry` + `runtime_test` pending 段，macOS 全量 ctest 73/73 |
| 变异验证：广播回退/classify 闸门/上限删除 | 已自动验证（红→还原绿） | 三组变异分别致 A-2 / B 场景 / 上限用例变红，均还原复绿 |
| 跨线程 pending 竞争 | 已自动验证（ASan/TSan 手跑） | 400 事件生产 × 50 轮 take 并发用例，ASan/TSan 均零报告 |
| macOS 真机三链路（裸二进制 + 捆绑包；冷 argv / 二次转发 / 运行期 URL / 运行期 odoc / LS 冷 URL / LS 冷文档 / 登记表派生） | 真机验证 | `docs/evidence/external-events-20261204/mac/`（r1–r8/m56/m7url/m7doc.jsonl，判据：事件恰一次、二次实例记 `secondary` 即退、procs 恒 1） |
| Windows H255 真机（schtasks 桌面会话；冷 argv / 二次混合批 / `--apply-association` 注册后 start 双击等价 / 协议 URL） | 真机验证 | `docs/evidence/external-events-20261204/win/`（round.log + w1–w5.jsonl；双击不双开=procs 恒 1 且 fo/fwd 恰一次；注销复原 assoc_left=no）；套件 67/67 见 win-test.log |
| Debian13 真机（xvfb+dbus；带参冷启动 / 二次混合批 / `gio open` 真实 MIME 关联） | 真机验证 | `docs/evidence/external-events-20261204/deb/`（d1/d2p/d2s/d3d.jsonl）；套件 64/64 见 ee-test.log |

载体观察项（详见归档 README"观察项"节）：① macOS AppKit 会把捆绑应用任意 argv 项合成 `openFile:`
投递，`file.opened` 可含 URL/旗标串（r1/r8p 实证），原生路径存在性过滤列为后续评估；② EventBus
回调栈内直接 `quit()` 在 AppKit 触发 run 期断言，应用侧退出必须走主线程命令；③ Windows 驱动脚本
若含中文注释需带 BOM 保存（PS5.1 按 ANSI 解码无 BOM UTF-8 会吞行，真机轮曾因此两轮假阴性）。

## 13. Phase B 设计增量（2026-12-04 定稿，补 §7.1"细节 Phase B 设计稿补充"）

**13.1 `relaunch(exe, argv)` 重载与 Windows 真实现**

- 新增 `bool relaunch(const fs::path& executable, const std::vector<std::string>& argv)`；
  旧单参重载 `[[deprecated]]`，语义 = `relaunch(exe, {})`。POSIX 用 `execv` 传
  `{exe, argv...}` 完整数组（argv[0]=exe）；成功不返回，失败返回 false。
  `FD_CLOEXEC` 纪律原样保留（锁/监听 fd 不跨 exec，回归用例守）。
- Windows：`CreateProcessW`（命令行 = exe + argv，按 MSVCRT 引号规则转义；
  `bInheritHandles=FALSE`，内核对象不继承）成功后**由 relaunch 自身 `ExitProcess(0)`**——
  与 POSIX"成功不返回"语义对齐；保存/确认必须在 pre_apply 之前完成（§7.2 口径）。
  创建失败返回 false，调用方继续。
- **单实例让位（kernel 侧配套，解 Windows 竞态）**：新增 `SingleInstance::release()`
  与 `Runtime::release_single_instance()`（停监听+放锁，幂等）。Windows 上 relaunch 前
  必须先让位，否则新进程撞存活互斥体 → 误判 Secondary → 把参数转发给垂死父进程后
  退出（应用消失）。POSIX 靠 execv+CLOEXEC 天然释放，但统一口径：**relaunch 前一律
  先 release**。让位后 `claim_instance()` 可重新竞取（relaunch 失败时的重试路径）；
  监听不自动重启——让位后继续运行则单实例保护缺失，应用侧须知悉（如实入文档，不假装可回滚）。

**13.2 `ApplyStrategy::pre_apply` 回调点**

- `ApplyStrategy` 新增虚方法 `bool pre_apply(const fs::path& package_path)`，默认返回
  true（存量策略零改动）；`apply_update(package, strategy)` 在包存在性校验之后、
  `strategy.apply()` 之前同步调用，返回 false → `unexpected(UpdateError::Cancelled)`。
- updater 与 kernel 解耦不破：回调内容由应用注入，框架不感知窗口/dirty。
- 时序口径（§7.2 原文收紧）：**可取消的确认与保存全部发生在 pre_apply；进入 apply
  之后只能收尾**。Windows 替换失败/拒绝 UAC 时进程可能即刻终止——该路径不保证
  保存完成，能力矩阵不得写"保证保存"。

**13.3 mdpad `update_apply` 迁移（消费方编排）**

- 命令标 `interactive=true`（注册期豁免超时，#5 能力）；显式策略：macOS
  `make_app_bundle_strategy` / Windows `make_nsis_strategy` / Linux `make_appimage_strategy`。
- pre_apply = `save_dirty_windows()`：框架 `window_dirty(index)` 判定脏窗 →
  `deliver_topic_to_window` 下发 `app.save_request{index}` → 前端回执 `update.save_ack{index,
  ok, path?}`：**有真实 `currentPath` 的脏窗**走 `fs.write` 回写原路径（保存经既有
  `serialize()` 队列，天然与用户操作互斥）；**无真实路径的脏窗无法静默保存**（mdpad
  无草稿/自动保存，"另存为"对话框属交互中断）→ 直接回执 `ok=false`，整批中止。
  native 在 Worker 线程等齐回执（池 ≥2，UI 线程不阻塞，无死锁；超时 15s 任一未达 →
  false → `Cancelled`，前端提示"存在无法自动保存的未保存内容/回执超时，已中止更新"）。
  不得声称保存成功（quit_guard 同款纪律）。
- relaunch 参数 = 保存回执中携带的真实文档路径（首个；单文档恢复为判据，多窗口多文档
  恢复列为残差）；`release_single_instance()` 后调 `relaunch(exe, argv)`。重启后文档恢复
  链路即 §5/§6：Windows classify、Linux openable_extensions、macOS odoc/startup path。
- **平台现状口径（2026-12-04 勘查）**：mdpad 更新包仅 macOS app-bundle zip
  （Windows/Linux 无打包脚本，`release-signing.md:54`/`README.md:176`）——Phase B 的
  mdpad 迁移 macOS 全链路真机验收；Windows 侧框架 `relaunch` 真实现以独立子进程证据
  验收（CreateProcessW 拉起 + argv 断言 + 父进程终止），mdpad Windows 更新端到端随
  打包脚本另议，不假装已验。
- §7.3 收口：deprecated 单参 `apply_update` 站点摘除；`check_deprecated_apply.py` 接受
  根目录参数，迁移后扫到 mdpad 站点（防线不撤）。

**13.4 判据（Phase B）**

- 单测：POSIX fork 子进程 execv 后 argv 断言（仿 apply_test "下载→404 终止" 模式）；
  `release()` 后再 `acquire()` 回 Primary、二次 `release()` 幂等；pre_apply 否决 →
  `Cancelled` 且不落盘；默认实现放行。
- 真机三平台（mdpad 应用级，顺带补 heuristic 摘除轮欠的验收）：运行期双击文档
  不双开；update_apply 重启后文档恢复、有路径 dirty 经回写不丢（无路径 dirty →
  中止不假装）；Windows 框架 relaunch 走 H255 schtasks 桌面会话独立证据；
  证据先归档 `docs/evidence/relaunch-<date>/` 再清理（规则 13；`.log` 需 `git add -f`，Phase A 轮教训）。

## 14. Phase B 实施记录（2026-12-04）

落地清单（与 §13 一一对应）：

- `updater/include/fns/updater/apply.h` + `src/apply.cpp`：`relaunch(exe, argv)` 重载——
  POSIX `execv{exe, argv...}` 成功不返回；Windows `CreateProcessW`（MSVCRT 引号规则在
  宽字符域内处理，规避 #25 ANSI 码页损伤）+ `bInheritHandles=FALSE`（内核对象不继承）
  成功后 `ExitProcess(0)`，与"成功不返回"口径对齐；创建失败返回 false 由调用方继续。
  单参 `relaunch(executable)` 标 `[[deprecated]]`，兼容壳转调双参。
- `ApplyStrategy::pre_apply(package_path)`：默认 true（存量策略零改动）；
  `apply_update(package, strategy)` 在包存在性校验后、apply 前同步调用，false →
  `unexpected(UpdateError::Cancelled)`，不进 apply、不落盘。
- 单实例让位：`InstanceChannel::release()`（POSIX 停监听+关锁 fd；Windows 停监听+
  CloseHandle 互斥体）→ `SingleInstance::release()` → `Runtime::release_single_instance()`
  （复位 role/attempted，`claim_instance()` 可重竞取；监听不自动重启，如实入 api.md）。
- `Runtime::deliver_topic_to_window` 由内部提为公开（api.md 承诺行本已存在）：应用层
  flush 定向下发与内核外部事件共用同一入口；线程约定（平台 UI 线程）写入头文件与 api.md。
- 闸门扩展：`scripts/check_deprecated_apply.py` 接受根目录参数（消费方仓库同扫）并纳入
  单参 `relaunch(executable)` 调用；fenestra 与 mdpad 双仓现均为 0 站点。
- mdpad 迁移（§13.3，mdpad 仓）：`update_apply` 改显式平台策略 + `interactive=true`
  豁免超时 + ctx 取 Runtime；`SaveFlushStrategy::pre_apply` 编排脏窗保存回执
  （`app.save_request` 定向下发 → 前端 `update_save_ack{index,ok,path}` → 15s 等齐，
  任一否决/超时/无真实路径 → Cancelled，前端提示"已中止更新"）；relaunch 前先
  `release_single_instance()`；argv=首个保存成功文档路径；新增 capability
  `update.save_ack`（Main 线程，仅记回执）。

验证分档（已自动验证/真机验证/未验证如实分档）：

| 判据 | 层级 | 证据 |
| --- | --- | --- |
| POSIX relaunch argv 完整往返（含空格/UTF-8，fork+execv 探针落盘断言）；不存在二进制返回 false | 已自动验证 | `apply_test::test_relaunch_argv`，macOS build（UPDATER=ON） |
| pre_apply 否决→`Cancelled` 且不进 apply；默认实现放行；缺包短路不调 pre_apply | 已自动验证 | `apply_test::test_pre_apply` |
| 让位语义：release 幂等、Secondary 让位同样安全、让位后新实例接管、同对象重竞取 | 已自动验证 | `single_instance_test` release 段 |
| 本机全量回归 | 已自动验证 | fenestra ctest 73/73（build-phaseB，UPDATER=ON）+ mdpad ctest 74/74 + tsc 零错误；`check_deprecated_apply.py` 双仓 OK |
| macOS arm64 干净机独立全量（192.168.2.219，全新构建） | 已自动验证 | fenestra(UPDATER=ON)+mdpad 全新构建通过；mdpad 树 ctest 75/77——`#43 system`＝SSH 会话无显示器（`!monitors.empty()`）环境性、`#61 cocoa_window_lifetime`＝close-about-native-slot-detach 1/9 子场景属 #19 窗口生命周期域、非 #6；Phase B 相关全过（apply/single_instance 让位/updater/mdpad_updater_verify/event_forwarding）；证据 `docs/evidence/relaunch-20261204/mac-arm64-219/` |
| Windows `CreateProcessW`+`ExitProcess` 真机（拉起新进程 + argv 断言 + 父进程终止 + 互斥体让位交接） | 已自动验证 | H255 `relaunch_win_test` ALL PASS：S1 不让位 relaunch 不返回+argv 往返、S2 让位后 child Primary+argv 往返、S3 holder 存活期 child Secondary（竞态实证）；`docs/evidence/relaunch-20261204/win/`；apply/single_instance 同机 Passed |
| mdpad 应用级 macOS 更新全链路（有路径 dirty 回写不丢、无路径 dirty 中止不假装、重启后文档恢复；顺带补双击不双开验收） | 真机验证（2026-12-04，219 显示器前真人两步） | 0.1.0→0.2.0 端到端通过：① 有路径 dirty 按原路径回写不丢（重启后 `~/Documents/e2e-open.md` 仍在且含追加文本）；② 单实例让位日志 `instance.released for:relaunch`；③ `execv` 原位重启 PID 保留（5986）并携带文档参数→重启即文档恢复（截图 `manual/01-reopened-0.2.0.png`）；④ `mdpad.app.old` 交换备份生成；验签链 069eddadc9e24647…、包体 sha256 7151aaf0…。无路径 dirty 中止分支代码路径已由 ctest 覆盖（真人无法构造"无路径"，未做该子场景真机复现）。首跑因 0.2.0 zip 未保留 `.app` 父目录（`swap_app_bundle` 需顶层 `*.app`）报「安装失败」——属 fixture 打包问题、非 #6 代码缺陷，`ditto -c -k --keepParent` 重打包后通过。证据 `docs/evidence/relaunch-20261204/mac-arm64-219/manual/`（`mdpad-update-e2e.log`＋`SUMMARY.txt`＋截图）；全链路搭建与 run 脚本同目录 |
| mdpad Windows/Linux 更新端到端 | 未验证 | 无打包脚本（§13.3 平台现状口径），不假装已验 |

> **2026-12-06 勘误（翻根）**：本稿写作时根 `README.md` 即中文全册手册；现根 `README.md` 为英文落地页（提交 `5a1cca3`），
> 手册在 `README.zh-cn.md`。本稿内不带行号的 `README` 引用按此理解；带行号的锚按两段位移换算（684 行逐行实测）：原行号 ≤ 396 → 现文 = 原 − 10（手册头部英文摘要块删除所致）；原行号 ≥ 397 → 现文 = 原 − 8（#10 WP-F 在「发布与代码签名」章追加 2 行）。
> 旧第 17 行起逐行对齐，684 行仅 3 处不符＝被改写的「文档」英文入口行、旧 447 行（#10 WP-F 重写）与旧 695 行（许可笔 Apache-2.0→MIT）。个别锚在翻根前已随手册正文增长而漂移，引用前回 `README.zh-cn.md` 现文核对。
> 历史段落不改写，仅本条追加。
> 本稿 `README.md:176`（「Windows/Linux 无打包脚本」）在翻根前已不对应该措辞（实测：旧 176 行是模板命令示例，手册现文零命中「无打包脚本」）；
> 该口径的真源是本稿自身的 §13.3 平台现状表，勿再指向根 README。
