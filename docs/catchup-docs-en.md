# 英文文档集设计（fenestra#11 追赶项 D · 文档半边）

> 状态：**已采纳（2026-12-05 夜，四裁决点全按本稿建议案落定＝A② 片段抽取＋一致性校验入 CI／B① `docs/en/` 平铺＋nav 加 English 分组／C① 教程 → matrix → README → api 的次序／D③ 自测计时先落账、外部测试者有则加）**。原「草案（未批准）」口径保留作历史。本稿只覆盖 #11 的「英文文档」半边；「2~3 个真实 showcase 应用」另立 WP（见 §5 边界），其中系统集成型 showcase 仍依赖 #8 的点击穿透残口（全仓检索 `ignore_cursor` / `WS_EX_TRANSPARENT` 零命中）。
> 证据锚点对本会话读到的 main `57cb855` 逐条复核；`4e062b9`（release 链笔）未触碰 `docs/**` 与 `mkdocs.yml`，锚点仍有效。体例对齐 `docs/catchup-window-system.md` / `docs/catchup-release-chain.md`。

## 1. 目标与边界

**目标一句话**：让零上下文的英文读者在不读任何中文的前提下跑通 `fns init → dev → build → 接命令 → 打包`，并且这套英文**不会**在下一次接口变更时和中文真源分叉。

**设计口径一句话**：可执行内容（CLI 命令行、`Fenestra.toml` 片段、C++ 声明、生成的 TS 片段）单源化，散文允许双份；站点形态改动最小化，先把「有英文」做出来再谈语言切换器。

**裁决点四个**（详见 §3）：A 反漂移载体、B 双语站点形态、C 第一批范围与次序、D「30 分钟跑通」判据的验收替身。批准前不动 `docs/` 内容、不动 `mkdocs.yml`。

## 2. 现状盘点（证据，对 main `57cb855` 复核）

| 事实 | 锚点 |
| ---- | ---- |
| **零英文文档**：`docs/` 无 `en/` 目录；全库检索 `Quickstart` / `Getting Started` 零命中；含 CJK 的行数＝getting-started 178/571、api 480/900、capability-matrix 545/701、README 316 | `docs/getting-started.md:1`（`# Fenestra 上手教程`）、`docs/api.md`、`docs/capability-matrix.md`、`README.md:5` |
| 文档站＝mkdocs-material 单语：`theme.language: zh`、**无 `plugins` 键**、`nav` 八项全中文标题；`markdown_extensions` 只有 admonition / superfences / highlight / tables / toc——**未启用 `pymdownx.snippets`**（方案 A② 的前置） | `mkdocs.yml:9-11`、`:25-33`、`:35-38`、`:40-47` |
| 部署面只有一条 docs 流水线：`paths` 触发 `docs/**` + `mkdocs.yml`，步骤＝`pip install mkdocs-material` → `mkdocs gh-deploy --force`；内部验收报告靠 `exclude_docs` 不入站 | `.github/workflows/docs.yml:5`、`:16-17`、`mkdocs.yml:35-38` |
| 漂移义务已制度化：「公开接口变更：同步 `docs/api.md`；面向新用户的流程变更：同步 `docs/getting-started.md` 与 README」——英文副本一旦存在，这条纪律自动变成双份改动 | `CONTRIBUTING.md:58` |
| **无任何中英一致性门禁**：`scripts/` 与 `tests/` 内检索 `capability-matrix` / `getting-started` 仅命中 `tests/hotkey_cocoa_tap_test.mm` 的注释引用，无校验脚本 | 本会话 grep（main `57cb855`） |
| 500 行质量闸门只管 C/C++ 扩展名（`.h/.hpp/.c/.cc/.cpp/.mm`），**markdown 豁免**——英文长文档不受该闸门约束，但也因此无行数纪律 | `scripts/check_line_limit.py:11-13` |
| `docs/_shared/` 现为纯静态资源（fonts + js），无既有 include/片段机制可复用 | `docs/_shared/fonts`、`docs/_shared/js` |
| examples 17 项中 12 个是 `*_smoke`，另有 `hello_window` / `leak_probe` / `acceptance` / `system_showcase`；后两者是真机验收驱动而非教程式范例 | `examples/` 目录清单 |
| 上手教程九节结构（环境准备→拿 CLI→建应用→写命令→接线→前端调用→热更新→构建打包→单实例/深链接）——英文版的节结构基线 | `docs/getting-started.md:1,7,31,40,70,98,219,303,333,360,404` |

## 3. 方案（四个裁决点）

### 3.1 裁决点 A · 反漂移载体

- **A① 整篇复制翻译**：成本最低，但 issue 判据第 3 条明文不欢迎（「翻译不产生双份事实源」），且与 `CONTRIBUTING.md:58` 的同步义务叠加后，每次接口变更＝两处改、必漏一处。
- **A② 建议：可执行内容抽片段 + 散文双份 + 校验脚本入 CI**。把命令块与代码片段抽到 `docs/_shared/snippets/*.txt`（如 `cli-commands.txt`、`fns-toml-shell.txt`），中英两版一律用 `--8<-- "_shared/snippets/<name>.txt"` 引用；`mkdocs.yml` 启用 `pymdownx.snippets` 并配 `base_path`。新增 `scripts/check_docs_i18n_parity.py`：①中英同名篇的 H2 节标题数与锚点集合对齐；②中英两篇均不得内联 fenced 代码块（可执行内容必须走 include）；③include 目标存在。挂进 `docs.yml` 作为红门，并把部署命令改开 `--strict`。
- **A③ 英文为真源、中文改 include**：方向正确但要把 571+900+701 行存量中文全量改写，且违反「中文真源 + dated 回写」的既有史料惯例。

**倾向 A②**：腐烂风险集中在可执行内容，散文双份的漂移只影响措辞不影响正确性。代价＝首次要做一次片段抽取（中文版同步改为 include，属可控的批量文本手术，需按「批量文本改写先分类＋快照后 diff」纪律做）。

### 3.2 裁决点 B · 双语站点形态

- **B① 建议：`docs/en/*.md` 平铺 + `nav` 增「English」分组**。零主题插件风险，`gh-deploy` 产物同站同结构，`docs.yml` 触发面不变（已在 `docs/**`）。页内顶部放中英互链。
- **B② material `i18n` 插件**：原生语言切换器，但要把 nav 拆成每语言一份并声明 `languages`，`mkdocs.yml` 结构性改动较大；收益在长期采用者体验。
- **B③ 独立英文子站/仓库**：排除——两个部署面＝两份事实源，比 A① 更糟。

**倾向 B①，B② 留作后续 WP**：先解决「有没有」，切换器等反馈到位再上。

### 3.3 裁决点 C · 第一批范围与次序

- **C① 建议：getting-started → capability-matrix → README（短版） → api.md**。理由：getting-started 直接对应「30 分钟跑通」判据；capability-matrix 是 issue 点名的「采用者第一份要读的文件」；api.md 900 行且按 `CONTRIBUTING.md:58` 随每次接口变更同步＝先译则漂移窗口最长，应在 A② 的片段机制跑顺后再做。
- **C② api.md 先行**：对外检索价值最高，但 480 行 CJK 内容＋大量签名代码块，未先建片段机制必成第二份真源。

### 3.4 裁决点 D · 「30 分钟跑通」判据的验收替身

issue 原文要求「可找一个外部测试者」。当前无外部测试者，需裁定替代口径：

- **D① 建议：隔离目录计时自测 + 三平台真机复跑**。本机干净目录（如 `~/fns-docs-en`）按英文文档逐条敲命令并计时，卡点按狗粮格式回填文档；Debian13（`192.168.50.130`）与 macOS（`192.168.2.219`）各复跑一遍，形成三平台证据落 `docs/evidence/`。诚实口径＝自我验收，不冒充外部视角。
- **D② 外部测试者**：需用户物色人选与渠道，时间不可控。
- **D③ D① 先落账，D② 有则加**：不阻塞第一批交付。

**倾向 D③**，并在交账评论里显式写明「外部测试者判据未满足，以自我验收＋真机复跑替代」——不写全绿措辞。

## 4. 工作包拆分与交付判据

| WP | 内容 | 判据 |
| --- | --- | --- |
| WP-A | 片段抽取机制（`docs/_shared/snippets/` + `pymdownx.snippets` + `mkdocs.yml` include 改造 + `check_docs_i18n_parity.py` 入 `docs.yml`） | 本地 `mkdocs build --strict` 无断链；校验脚本对故意错位的副本必红（变异实测，非推理）；中文版内容逐字不变（仅代码块替换为 include） |
| WP-B | `docs/en/getting-started.md` | 九节与中文版锚点对齐；D① 计时跑通并落证据；术语与 capability-matrix 命令名逐字一致 |
| WP-C | `docs/en/capability-matrix.md`（双语导航互链） | 平台×能力矩阵行数与中文版逐项互证；缺口行（含长跑 soak）如实保留不粉饰 |
| WP-D | `README.md` 英文短版（仓库首页双链） + `docs/en/api.md` | api 英文版的签名/错误码块全部走 include，零内联可执行内容 |
| WP-E | `mkdocs.yml` 语言分组收尾（是否升 B② 视反馈） | 站点导航双语可达、`docs` 流水线绿 |

## 5. 边界（不做）

不做机器翻译批量铺页；不做 zh-Hant；不翻 `docs/catchup-*.md`、`docs/acceptance-*`、`docs/verification/`（内部史料与验收件，后者本就不入站）；不在本稿内动 `examples/`（showcase 另立 WP，且系统集成型受 #8 点击穿透缺口阻塞）；不为英文文档新增任何能力声明——所有平台/验证层级标注一律回指 capability-matrix 与既有证据档。

## 6. 风险

1. **快照漂移窗口**：本会话期间 main 仍在推进（本地 `9b63422`/`aec93a5`/`9a73658` 未推，另有会话在改 `release.yml` / `sign_windows.ps1` / `system_showcase`）。WP-A 的中文 include 改造若与并行 docs 笔同改 `docs/getting-started.md`，会撞车——动笔前必查该文件 mtime。
2. **`--strict` 未启用**：现流水线为裸 `mkdocs gh-deploy --force`（`docs.yml:17`），断链不红。WP-A 若引入 include 而不开 strict，等于无门禁；开 strict 可能暴露既有告警，需先量一次。
3. **批量文本手术风险**：中文版把代码块换成 include 属全仓文本批改，须按「先分类命中项、占位保护、快照变换后 diff 当后置判据」执行，不得顺手改术语。

## 7. WP-A / WP-B 交付实测（2026-12-05 夜，本机 macOS）

判据全部实测，不靠推理：

| 判据 | 结果 |
| --- | --- |
| 抽取无损 | 脚本逆向展开 include == 原件逐字节相同（首轮 FAIL 抓到缩进块双重缩进，修正为「片段存原文、include 落 col 0」后 PASS） |
| 渲染中性 | 抽取前后各自 `mkdocs build`，正文 `<article>` 逐字节相同；两页各渲染出 34 个 `class="highlight"` 代码块 |
| 片段语法 | **`--8<-- "path"` 才生效**——`{!include path!}` 在 site-packages 装的 pymdownx 13.1.2 里按字面量渲染（34 处原样出现在 HTML 中），由本地 build + `grep -- '--8<--'` 归零确认 |
| 门禁必红 | 五项变异实测全红：ZH 退回内联块（同时命中「include 序列不等」与「残留内联代码块」）／EN 片段名拼错／EN 少一节 H2／EN 散文夹中文／EN 丢锚点；还原后 `sha256` 两侧相同并复跑绿 |
| 断链 | `mkdocs build --strict` 全站 0 warning、0 error（仅 CLI 的 mkdocs 2.0 预告横幅） |
| CI | `docs.yml` 现为「parity 脚本 → `gh-deploy --force --strict`」；`mkdocs.yml` 启用 `pymdownx.snippets`（`base_path: [docs]` + `check_paths: true`）并加 `English` nav 分组 |

顺带记录一处既有渲染事实（非本轮引入，抽取前后 HTML 相同）：中文教程「平台额外依赖」列表里 `- **Linux（Debian/Ubuntu）**：` 之下的缩进围栏，被 superfences 提到列表外渲染成独立代码块。英文版同位置同形态，读者观感一致，暂不改结构。

## 8. 翻根裁决（2026-12-06 追评 · 澄清 §3.1 A③ 的适用范围）

### 8.1 触发与现场实测

- 渲染事实：GitHub / Gitee 仓库首页渲染**默认分支的 `README.md`**。官方 About READMEs 现行文本只写多份 README 按目录优先级取一份（`.github` → 根 → `docs`），页内 `language` / `locale` 零命中，**没有 README 语言版本或按访客语言自动切换的机制** ⇒ 英文访客除非主动点开关行，首页拿不到任何英文。
- 盘量（对 `f99a0be` 实测）：`README.md` ＝ 700 行 / 7,412 个汉字 / 52,884 字节 / 34 个 fenced 代码块；`特性` 一节 24 条要点含单条 1,100 字级长句。全仓引用 `README.md` 共 **37 处 / 22 文件**，其中活文档 26 处、史料 11 处（`docs/verification/session-end-2026-12-03.md` 与四篇 `catchup-*.md`）。

### 8.2 裁决

- **采纳「搬运式翻根」**：根 `README.md` ＝ 英文瘦落地页（现 `README.en.md` 的 75 行内容提升为根），中文 700 行整篇 `git mv` 为 `README.zh-cn.md`，两文件顶部双向开关。英文侧零新增声明（沿用 §7.1 的逐句溯源表）。
- **否决「根 README 全量对译」**：`--8<--` 片段只在 mkdocs 构建期展开，GitHub 渲染原样输出，故 34 个代码块要么复制成**无门禁的第二真源**（正与本设计稿 A② 的初衷相反），要么额外做「构建期从中文版生成英文代码块」的工具＋闸门；叠加 200–300 处能力声明的逐条回核，成本与风险均高于收益。
- 与 §3.1 A③ 的关系：A③ 当年被否的是「把存量中文正文改成 include」，**本裁决不动中文正文语义**，`docs/en/` 仍按 A② 共用片段真源；变的只是根 README 的语言分工与首页可见性。据此 A③ 的否决结论继续有效，仅在此标明适用边界。

### 8.3 分批与各自判据

| 批 | 内容 | 判据（全部实测） |
| --- | --- | --- |
| WP-G | 本节设计稿（裁决＋边界＋分批） | 无代码改动；数字与引用面均给出实测命令 |
| WP-H | 文件互换＋顶部开关 | `git diff --stat` 只出现 rename 与新建；英文页 10 个短语逐个回指中文原文（脚本 FOUND）；`all green` / `fully verified` / `passed` 0 命中；链接与反引号路径逐个存在性核 |
| WP-I | 26 处活引用改指 | 先分类（指「手册内容」→ `README.zh-cn.md`；指「项目入口」→ 留 `README.md`），占位保护，变换前后各存快照并以 diff 作后置判据；`docs/api.md` 那 1 处须**先声明新基线锚**（原锚＝反展开逐字节等于 `4c088bd`，改后改钉「等于 `4c088bd` ＋声明的该处 hunk」）；改完复跑 parity 与 `--strict` |
| WP-J | 11 处史料不动正文 | 只在涉事文件末尾追加一行 dated 勘误（写作时根 README 为中文手册，此后根 README 为英文、手册移 `README.zh-cn.md`），不改写历史段落 |
| WP-K | 英文深内容按章铺 `docs/en/` | 每章一批，一律走 A② 机制：中文原块抽 `docs/_shared/snippets/<page>/`、中英同序 include、四例变异必红（缺 H2／片段名拼错／散文夹中文／内联代码块）、`mkdocs build --strict` 0 警告、H2 与锚点集合对齐、未验项照写未验 |

章节次序建议（按对外检索价值）：`发布与代码签名`（122 行）→ `自动更新`（151 行）→ `工程 CLI（fns）`（43 行）→ `性能基准`（24 行）→ `帧协议摘要`（14 行）。

待裁单列：`packages/fenestra-client/README.md`（npm 发布件内含的中文说明）是否同批双语——它跨打包面，建议单独立项，不在 WP-H 顺路改。

### 8.4 时机、触发面与边界

- 每批等上一批 CI 收账后再推（本轮 `f99a0be` 的 `CI` 尚在途）。
- 触发面实测：`docs/**` 与 `mkdocs.yml` 改动点 `docs.yml`（parity 红门 → `gh-deploy --force --strict`）；只改根 README 点 `ci.yml` ＋ `release.yml`（`docs.yml` 的 paths 过滤会跳过）。`release.yml` 的 `publish` 门默认 `false`，`5d6caf5` 与 `f99a0be` 两本均实测 `publish = skipped` ＋两侧 0 tag。
- 边界（不做）：不改 `theme.language`、不上 material 语言切换器（B② 仍留后续 WP）、不动 `docs/evidence/**`、不把根 README 变成第二份命令真源（命令一律链回中文页或走 `docs/en/` 片段）。

### 8.5 WP-H 落地记录（2026-12-06 追评，仅追加，不改写 §8.1–§8.4）

§8.2 的裁决已按 WP-H 执行，实测结果与当时的盘量口径有两处出入，照此记账：

- 落地形态＝`git mv README.md README.zh-cn.md` ＋ `git mv README.en.md README.md`（两条 rename，无新建内容），随后只做路径重指与开关行调整。行数变化＝根 `README.md` 75→**78**（新增中文开关行＋口径段改写），`README.zh-cn.md` 700→**690**（删去 §「双语首屏」的 9 行英文摘要块＋空行，该摘要已被根页面整体承担）。
- **`README.en.md` 的引用面实测**：翻根前全仓对该路径的引用共 **4** 处（`CONTRIBUTING.md:60`、`README.md` 内 2 处＝开关行与文档段、`code-wiki/en/README.md:94`），WP-H 全部改指新路径，改后 `grep -rn 'README\.en\.md'` 只剩 **1** 处＝本稿 §8.2 的裁决原文（史料表述，按 §8.4 不改写历史段落）。§8.1 盘量的「`README.md` 37 处 / 22 文件（活文档 26＋史料 11）」是**另一条线**：根 README 变英文后，那 26 处活引用的语义目标已是 `README.zh-cn.md`，改指仍归 WP-I，未随本笔动。
- WP-H 判据实测：英文侧逐短语回指中文原文，溯源脚本 **28 项全 FOUND、0 MISS**（`/tmp/fns-wph-trace.sh`，条目数＝脚本内 `^trace ` 计数实测；初记 29 系误计，勘正见 §8.6）；`all green`／`fully verified`／`passed` 在根 README 共 2 处命中，**均出现在「不把未验写成已验」的否定句内**（`:54`、`:55`），无肯定式全绿措辞；根 README 的 14 个链接目标与 15 个反引号路径/命令存在性逐个核，MISS 为空；`scripts/check_docs_i18n_parity.py` → `OK: 3 篇…`（exit 0）；`mkdocs build --strict` → exit 0，构建告警/错误 **0 行**（日志里唯一含 "warning" 的行＝mkdocs CLI 的 2.0 预告横幅，非构建告警）。
- WP-I 清单补充（本轮实测新见）：`docs/en/` 三页含 "README" 表述共 **3** 处——`docs/en/api.md:476` 指的是**他仓** `desktop/README.md`（不是本仓根 README，勿改）；`docs/en/capability-matrix.md:216`「README auto-update chapter」与 `docs/en/getting-started.md:222`「release and code signing chapter of the README」在翻根后语义目标已是 `README.zh-cn.md`，属 WP-I 的活引用改指，且这两页受 parity 闸约束 ⇒ 须中英两侧同批改。
- 触发面复核：本批改到 `docs/catchup-docs-en.md` ⇒ `docs.yml` 会点着（paths 含 `docs/**`），与 §8.4「只改根 README 才跳过 docs 流水线」的分支判断一致。

### 8.6 重放记账（2026-12-06 追评，仅追加，不改写 §8.1–§8.5）

本批五笔落定后，远端 main 已被另一车道推进三笔（`0c04af9` / `de61fd4` / `6730580`＝#10 WP-F 发布链单一真源），
两支同源 sha 因此变更，并把 §8.5 的两个数字口径覆写：

- **sha 映射**（本批在推前被重放两轮，中间代 sha 已全部作废；现枝钉在 `bd124ff` 之上）：
  `d185d54`／`cde894b`→**`390d894`**（设计稿 §8）、`43df90a`／`ed1bc9f`→**`5a1cca3`**（WP-H 翻根）、
  `d0ef32b`／`01f17c8`→**`0f07d98`**（WP-I）、`71b8906`／`fd33754`→**`222a24e`**（英文 matrix #29 行）、
  `307bef5`／`c28d4ed`→**`dcb7374`**（史料勘误）、`255bc27`／`4909079`（锚点重钉）、`e3aae27`／`cad2af8`（计数勘正）。
  ⇒ 教训入账：**未推批次里的「提交 sha」引用经不起第二次 rebase**——本批两轮都需回改指针，
  下轮起勘误段只指文件与章节，不钉提交号（钉号仅在推送定稿那笔之后写）。
- **唯一冲突＝根 `README.md` 整篇**（对方在 700→702 行版本上改了「发布与代码签名」章）。确定性解法＝
  根 `README.md` 取本批的英文落地页（78 行），`README.zh-cn.md` 取对方版本重放 WP-H 整形补丁。三项后置判据全中：
  手册 **692** 行；与 §8.5 那版手册比只多对方 3 行（`:387-388` 新增＋`:439` 改写，零丢失）；
  与对方根 README 比只剩翻根整形 3 处（开关行、摘要块删除、「文档」入口行）。
- **第二轮重放的撞面＝对方 MIT 许可笔（`bd124ff`）**：该笔同时改 `README.md`（根中文手册，行 4 徽章／行 697 正文）
  与 `README.en.md`（行 4／行 70），而本批的翻根笔把 `README.en.md` 删除、把 `README.md` 改名 ⇒
  冲突形状＝`README.md` 内容冲突＋`README.en.md` 我方删／对方改。解法＝根英文页取本批 78 行版并就地
  MIT 化两行、手册按 `bd124ff:README.md` 逐行重建（索引切片，非 `git apply`——整形补丁的上下文含行 4 徽章，
  被许可笔改掉后 `git apply` 直接拒收），`README.en.md` 保持删除。三项判据复核：手册 **692** 行；
  与对方根 README 只差翻根整形 3 处（`6c6`／`8,17d7`／`64c54`）；与上一版手册只差许可 2 行；根英文页只差许可 2 行
  ⇒ 对方许可笔零丢失、我方翻根零丢失。全树 `Apache` 残留经这轮之后为 0（`docs/` 侧本批未涉）。
- **§8.5 的行数口径按此覆写**：`README.zh-cn.md` 不是 700→690，重放后是 **702→692**。
- **锚位移由单段变两段**（684 行逐行实测，仅 3 处不符＝被改写的「文档」英文入口行、旧 447 行＝#10 重写、旧 695 行＝MIT 许可笔）：
  原行号 ≤ 396 → 现文 = 原 − 10；原行号 ≥ 397 → 现文 = 原 − 8（对方那 2 行落在发布章）。
  ⇒ 六篇史料勘误的位移段已改写为两段式，翻根笔引用随第二轮改指 `5a1cca3`；受影响的现位数字重钉为
  `docs/capability-matrix.md`「自动更新」章 `:534-684`、`docs/updater-win-apply.md` NSIS 口径 `:649`／`:667`、
  `docs/cmdgen-serialization.md` 绑定生成段 `:506`（`:26` 在位移点之前，不变）。每个重钉值都按现文取过一次正向锚，非推理。
- **§8.5 两处数字/口径勘正**：溯源脚本条目实测 **28**（`grep -c '^trace ' /tmp/fns-wph-trace.sh`），§8.5 记作 29 系误计，已就地改正；重放后重跑仍为 28 FOUND／0 MISS。
- **§8.5 的 parity 表述需勘正**（本轮变异实测）：`check_docs_i18n_parity.py` 只比片段序列、显式锚集合、H2 计数、
  以及「英文正文反引号外无中文」，**不比正文语义**。⇒ 「这两页受 parity 闸约束，须中英两侧同批改」不成立：
  只改英文那行、中文不动，闸门仍 exit 0；往英文散文里塞中文才会 FAIL（实测后已按字节还原）。
  「中英同批」因此是**人为纪律而非门禁**，本批照旧同批执行，但记账不再把它写成闸能保证的事。
