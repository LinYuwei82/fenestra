# Showcase 应用集设计（fenestra#11 追赶项 D · showcase 半边）

> 状态：**草案（未批准）**。四个裁决点见 §3，批准前不动 `examples/`、`CMakeLists.txt`、`.github/workflows/`。本稿只覆盖 #11 的「2~3 个真实 showcase 应用」半边；英文文档半边已由并行会话按 `docs/catchup-docs-en.md`（已采纳）落笔（本地 `6293476`，未推，远端仍 `f41df45`），本稿与其零文件交集。
> 证据锚点对本会话读到的本地 `299155b` 逐条复核；动笔前已查 `docs/**`、`examples/system_showcase/**` mtime（最后一次写 00:10，归属对面会话）。showcase③（#11 拆单口径的 WP-D）按既定裁决延后至 #8 关账，本稿只留占位与升格条件。

## 1. 目标与边界

**目标一句话**：让读者在仓库里看到「一个真实应用长什么样」——不是 smoke 的断言脚本，而是能打包、能跑、README 能力声明与 capability-matrix 逐项互证的完整小应用。

**设计口径一句话**：showcase 与 smoke 的分工＝smoke 证明「API 能用」，showcase 证明「应用这样写」；因此 showcase 一切从简（单二进制、零前端工具链），复杂度只花在被点名要教的能力面上，CI 复用 fns_add_e2e_test／e2e_guard 既有语义，不发明新门禁。

**编号namespace提醒**：`docs/catchup-docs-en.md` §4 的 WP-A…E 是**英文文档**工作包；#11 拆单口径的 WP-A（英文最小集）／WP-B（showcase①）／WP-C（showcase②）／WP-D（showcase③，延后）是**issue 级**拆分。两套 WP 号同仓并存，引用时必带「文档/issue」前缀，本稿一律用 issue 级口径（WP-B／WP-C／WP-D）。

## 2. 现状盘点（证据，对本地 `299155b` 复核）

| 事实 | 锚点 |
| ---- | ---- |
| issue 判据原文：showcase 各覆盖一类形态（简单工具型＝命令+事件+打包全链路；文档驱动型＝mini 编辑器，覆盖 file.opened＋单实例＋dirty/quit_guard＋fs 临时 scope；系统集成型＝依赖追赶项 A）；且「每个应用三平台构建 + 核心 E2E」「README 能力声明标注平台与验证层级，不写全绿措辞」「README 顶部链接到对应发布产物」 | issue #11「修法 2/3/4」与「判据」节 |
| examples/ 17 项＝12 个 `*_smoke` + `hello_window` + `system_showcase` + `acceptance` + `leak_probe` + `commands.h`/`platform_factory.h`；无一是教程式应用 | `examples/` 目录清单 |
| smoke 的前端形态＝C++ 内联 `config.start_html` + `kIpcClientJs` 拼单文件 HTML，三平台零 node 依赖可跑 | `examples/ipc_smoke/main.cpp:22-31`；`include/fns/frontend/ipc_client.h` |
| 三平台宿主工厂现成：`make_host_platform()` | `examples/platform_factory.h` |
| examples 全部受 `FENESTRA_BUILD_TESTS` 门控（顶层默认 ON、子项目消费默认 OFF）——showcase 若同侧门控，宿主应用默认构建不背它 | `CMakeLists.txt:125-133` |
| E2E 既有语义可直接复用：`fns_add_e2e_test`＝`e2e;gui` 标签＋`FNS_STRICT_CSP=1`＋Linux xvfb 前缀＋Windows `e2e_guard` 无桌面 77 跳过 | `CMakeLists.txt:1385-1444`（函数定义与调用点） |
| `system_showcase` 刻意不进 ctest（真机档由剧本＋探针对拍，证据落 `docs/evidence/`），七模式 hotkey/autostart/state/frameless/focus/instance/instance-page；`299155b` 刚拆 `common.h`+`modes_*.cpp` 守 500 行闸 | `CMakeLists.txt:1359-1368` 注释与目标定义 |
| CI＝ci.yml 五 job（windows / unix×2 / perf / bench-history / quality），examples 随顶层构建全平台编译；`fns-gen --check` 已对 `examples/commands.h`、`examples/demo_commands.h` 挂回归 | `.github/workflows/ci.yml:12,91,181,240,307`、`:38-39` |
| 500 行质量闸只管 C/C++ 扩展名，markdown 豁免——showcase 源码天然受闸，README 不受 | `scripts/check_line_limit.py:11-13` |
| showcase① 素材面：剪贴板三平台已实现（cocoa/win32/x11 各有 `clipboard_set_text`/`clipboard_get_text` 实现文件）；**但无剪贴板变更监听 API**（全仓 `clipboard.*listener` 零命中）＝历史类应用必须 app 层轮询，能力表要如实标注 | `include/fns/kernel/runtime.h:165-173`、`include/fns/kernel/platform.h:182-189`、`src/platform/{macos/cocoa_system.mm,windows/win32_system_clipboard.cpp,linux/x11_system_gtk.cpp}` |
| showcase② 素材面全在 kernel：`quit_guard_supported`＋dirty 标记＋save/确认框流程（`runtime.h:332-344`）、`file.opened` 发布与启动期缓冲 `take_pending_documents`（`runtime.h:147-152`）、单实例声明与 `claim_instance/release_single_instance`（`config.h:116-118`、`runtime.h:139`）、`FsTemporaryScope` 对话框精确放行（`fs_scope.h:22-28`、`runtime.h:71-73`） | 同左 |
| 打包链素材：`fns package`（#10 WP-C＝zip 直出/DMG 收编/CPack 转发）已落 CLI；`fns init` 模板出 vite 工程＋注释态 Fenestra.toml 样例（vanilla/Vue/React 三皮） | `tools/cli/src/package_cmd.h:1-9`、`tools/cli/src/templates_project.cpp:113-171`、`tools/cli/src/templates_extra.cpp:25-221` |
| 前端 npm 包＝`@fenestra-js/client` v0.1.1（Promise invoke／AbortSignal／事件订阅） | `packages/fenestra-client/package.json:2-4` |
| showcase③ 硬缺口未变：点击穿透在源码侧零命中（`ignore_cursor`/`WS_EX_TRANSPARENT` 仅存在于 docs 提及）；#8 仍 OPEN（真人五项未收） | 本会话 grep（`299155b`）、`gh issue list` 实测 #8 open |

## 3. 方案（四个裁决点）

### 3.1 裁决点 A · showcase①（简单工具型）选型

- **A① 剪贴板历史**：issue 点名候选。覆盖命令（增删查清）+ **应用层事件推送**（新记录 publish → 前端订阅刷新）+ 窗口持久化 + `fns package` 全链路。代价＝剪贴板变更无系统级监听（§2 盘点），必须 app 层轮询 `clipboard_text()`，README 能力表要写明「变更检测＝框架侧轮询，非系统事件」，否则违反「不写全绿措辞」纪律。
- **A② 计算器**：issue 另一候选，但纯「前端→命令→回包」，无事件面、无持久化，达不到判据里「命令 + 事件 + 打包全链路」的覆盖面，只配当 getting-started 的既有示例。
- **A③ 番茄钟/定时提醒**：事件面最自然（tick 推送 + `notify()`），但通知真机档跨平台成本高于轮询。

**倾向 A①**：判据覆盖最全、全部能力有 kernel API 与三平台实现背书，轮询缺陷以「能力表标注＋验证层级」方式如实入档。

### 3.2 裁决点 B · 前端形态与目录结构

- **B① 建议：内嵌单文件 HTML（raw string 独立成 `ui.cpp`/`ui.h`），零前端工具链**。理由：①E2E 三平台无 node 步骤，不与 ci.yml 现有五 job 结构打架；②smoke 已验证该形态（`ipc_smoke/main.cpp:22-31`），showcase 只是把它做大并按「应用该有的样子」分文件（`main.cpp` 组装＋`commands.cpp` 命令注册＋`ui.cpp` 界面文本＋`app.h` 状态）；③「真实」的重心在 C++ 侧应用结构，vite 链已由 `fns init` 脚手架＋英文教程承担示教，showcase README 用一节展示「把 ui 换成 vite dist + Fenestra.toml」的迁移路径即可。
- **B② 真 vite 前端工程入库**：最贴近 `fns init` 产物，但 CI 三平台都要加 npm 步骤、e2e 依赖 node 与网络，且 examples 的「随顶层构建」语义被打破。
- **B③ 混合（①走内嵌、②走 vite）**：两套示教形态＝两套 CI 编排，第一批不值得。

**目录命名**：issue 原文写 `showcase-*`，仓库既有惯例是 snake_case 目录（`system_showcase`）——建议 `examples/showcase_clipboard/`、`examples/showcase_editor/`，同目标名（`showcase_clipboard` 等），避免一个仓库两种大小写。

### 3.3 裁决点 C · CI 覆盖深度（判据「三平台构建 + 核心 E2E」的落地形态）

- **C① 建议：三件套全上**——①顶层 `add_executable`＋`FENESTRA_BUILD_TESTS` 门控（三平台构建免费获得，windows 目标记得进 `fns_copy_webview2_loader` foreach）；②每应用 ≥1 条 `fns_add_e2e_test`（复用 STRICT_CSP/gui 标签/77 跳过，不新增 workflow 文件）；③有 `.h` 命令声明则进 `fns-gen --check` 步（同 `examples/commands.h` 待遇）。
- **C② 只构建不 E2E**：GUI flake 面小，但判据明文要核心 E2E，不达标。
- **C③ 另立 showcase.yml workflow**：与「复用 build-ci 经验」判据相悖，且多一条流水线多一份维护。

**E2E 断言口径**（防永绿）：showcase① 剧本＝启动窗口 → 程序内 `set_clipboard_text` → 等 app 层捕获 → invoke 历史查询命令断言含该条 → quit；showcase② 剧本＝`file.opened` 注入路径 → 编辑置 dirty → 调保存断言落盘 → **quit_guard 走 headless 分支**（`is_dirty` 回调判定路径自动化，原生确认框留真机档，README 标注验证层级差）。反向锚：故意断开捕获轮询/保存路径时用例必红（变异实测，非推理）。
**system_showcase 不并入 ctest 的既有裁决不动**（真机剧本属性），它属 WP-D 素材。

### 3.4 裁决点 D · 文档与发布产物挂接（判据「README 顶部链接到对应发布产物」）

- **D① 建议：README 先落、发布产物链接留占位**。每个 showcase 目录一份 `README.md`（中英各一节或互链对面英文批——归口与对面 WP 协调，见 §5），能力表逐行标「平台 × 验证层级（CI e2e / 真机档 / 未验）」，行内容回指 `docs/capability-matrix.md` 对应行，不新增能力声明。仓库 release 附件当前只发框架产物（CLI/库），showcase 二进制**暂不进 `fns release` 通道**——判据的「发布产物」以「CI 构建产物可下载 / 本地 `fns package` 复现命令」替代口径落 README，正式挂发布留 #10 发布轮裁定。
- **D② showcase 直接进发布附件**：要动 release.yml 与发布链（对面 #10 账），跨账本改动，第一批不做。

**倾向 D①**，并在 #11 交账评论显式写明「发布产物链接为替代口径，正式挂载待裁」——不写全绿措辞。

## 4. 工作包拆分与交付判据（issue 级 WP-B / WP-C / WP-D）

| WP | 内容 | 判据 |
| --- | --- | --- |
| WP-B showcase① `examples/showcase_clipboard/` | 命令+事件（app 层轮询捕获）+窗口状态持久化+`fns package` 演示；≤4 个源文件，单文件 <500 行 | 三平台构建绿；`e2e_showcase_clipboard` 进 ctest 绿且变异必红；README 能力表与 capability-matrix 互证、轮询缺陷如实标注；本地 `fns package` 出包实拍落 `docs/evidence/` |
| WP-C showcase② `examples/showcase_editor/` | mini 编辑器：file.opened（含启动期 pending 队列）+单实例转发+dirty/quit_guard+fs 临时 scope；覆盖「最难的退出语义」 | 同上 CI 判据；quit_guard headless 分支 e2e 绿＋原生确认框真机档另拍（mac/win 各一，未拍前行列「未验」）；README 明确对照 mdpad 缩小了哪些面 |
| WP-D showcase③ 系统集成型（**占位，延后**） | 升格候选＝`system_showcase` README 化 或 新 `showcase_dock`；前置＝#8 关账＋点击穿透（`ignore_cursor`）落地＋真人五项收档 | #8 关账后另起设计小节，本稿不展开 |

## 5. 边界（不做）

不碰 `docs/en/**`、`docs/getting-started.md`、`mkdocs.yml`、`scripts/check_docs_i18n_parity.py`、`examples/system_showcase/**`（对面会话在途件，showcase README 的英文副本归 #11 英文批机制，走片段抽取纪律）；不动 `release.yml` 发布链；不为 showcase 新增任何 kernel 能力（缺口如实标注或轮询绕开）；不引第三方前端依赖进 showcase；不把 system_showcase 并入 ctest；不在本稿阶段动 `CMakeLists.txt`（批准前零文件改动）。

## 6. 风险

1. **并行会话撞车**：对面正推英文文档批（`6293476`/`299155b` 未推，远端 `f41df45`），其后续可能续 `docs/api.md`／capability-matrix 英文件——本稿落地笔若需回指这些文件，动笔前必重查 mtime 与 HEAD，引用一律钉当时 sha 而非「main」。
2. **GUI e2e flake 前科**：#25 刚为毫秒余量计时 flake 立过账（结构定序取代计时窗口）；showcase e2e 一律用「命令回包/文件落盘」等结构判据定序，剪贴板轮询等待用事件/轮询收敛判据而非固定 sleep。
3. **Windows 无桌面会话**：runner 与 SSH 真机的 77-跳过语义已就绪，但「跳过」≠「通过」，交账文案须区分三平台实跑与 77 跳过面（引用 `ci.yml` per-job 日志实锚）。
4. **500 行闸**：showcase② 的 quit_guard 语义最重，若 `main.cpp` 膨胀按 system_showcase 的结构性拆法（分文件，不 NOLINT）。
5. **剪贴板轮询的观感**：README 若把它写成「实时监听」即违反纪律——能力表首行就钉死「变更检测＝≤Nms 轮询，框架无系统剪贴板事件」。

> **2026-12-06 勘误（翻根）**：本稿写作时根 `README.md` 即中文全册手册；现根 `README.md` 为英文落地页（提交 `5a1cca3`），
> 手册在 `README.zh-cn.md`。本稿内不带行号的 `README` 引用按此理解；带行号的锚按两段位移换算（684 行逐行实测）：原行号 ≤ 396 → 现文 = 原 − 10（手册头部英文摘要块删除所致）；原行号 ≥ 397 → 现文 = 原 − 8（#10 WP-F 在「发布与代码签名」章追加 2 行）。
> 旧第 17 行起逐行对齐，684 行仅 3 处不符＝被改写的「文档」英文入口行、旧 447 行（#10 WP-F 重写）与旧 695 行（许可笔 Apache-2.0→MIT）。个别锚在翻根前已随手册正文增长而漂移，引用前回 `README.zh-cn.md` 现文核对。
> 历史段落不改写，仅本条追加。
