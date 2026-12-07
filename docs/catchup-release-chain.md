# 追赶项 C · 发布链收进 fns（fns release 一条龙）— WP-A 设计骨架

> 对应 issue #10（含吸收 #20 `fns package`）。本文原为设计骨架，**2026-12-05 用户裁决 §10 Q1–Q5 与 §5 后转已批准**，
> 串行位次＝#9 已关账（评论 7435737235），本单为队列当前档。

## 1. 目标与非目标

**目标**
- 单一入口 `fns release` 串起：build → 资产打包 → 签名/清单 → 校验 → 上传 GitHub Release → 状态表。
- 消灭半发布温床：tag 已推但资产/清单未发（lin-notes 半发布规则）；三列状态表（tag / 资产 / 更新清单）缺项显式标红。
- 断点重跑幂等；未签名清单不可上传。
- 应用侧发布脚本归位（mdpad DOGFOODING #20：DMG 靠应用侧 ~40 行 hdiutil 自补）。

**非目标**
- 不重造传输/验签零件：`fns-sign`（Ed25519 清单签名/校验，tools/sign）、updater（keyring/public_key_hex 验签）、CI `release.yml` 均为既有真源，本设计只做编排。
- 不改清单格式：沿用 CI 既有信封产物约定——信封 `manifest-<platform>.json`（`payload`/`signature` base64）＋ payload `manifest-<platform>.payload.json`（lin-notes 签名信封条目在 CI 侧的落地形态），不另造 `.sig` 文件，也不做 payload 内嵌签名。
  - **2026-12-07 勘正（本条已被更新器 v2 重建覆写，原文保留为历史）**：清单形态随 `docs/updater-v2-rebuild-plan.md` WP-6 改为**单份多产物** `manifest-feed.json` ＋ `manifest-feed.payload.json`，payload 身份＝`schema: 2` + `format: "fns-v2"`、`files[]` 每项 `url` + base64 `sha512`（＋可选 `size`/`platform`/`arch`）。本节其余编排结论（三列状态表、未签不可上传、断点幂等、镜像二次 dispatch）不变；读本节任何「每平台两份」处按本条更正。
- v1 不实现 Windows 双链（GitHub + Gitee 镜像）自动化——镜像发布判例（下载即定死清单、每轮二次 dispatch）另案，状态表预留列即可。

## 2. 零件现状（实物依据，引用前先核）

| 零件 | 入口 | 凭据面现状 |
|---|---|---|
| 构建嵌入 | `fns build --dir`（embed+zstd，CPack 产物） | 无 |
| 清单签名 | `fns-sign sign --manifest <payload.json> --key <secret.hex>`；`verify` 带 `--envelope` | 明文 hex 私钥**文件路径** |
| mac 签名 | `scripts/sign_macos.sh` | `FNS_MACOS_SIGN_P12` + `FNS_MACOS_SIGN_P12_PASSWORD`（临时 keychain，用毕删除）；缺证书打印 skip |
| mac 公证 | `scripts/notarize_macos.sh` | 双路：`FNS_NOTARY_APPLE_ID/PASSWORD(/TEAM_ID)` env 或 `--keychain-profile`；均无则 skip |
| win 签名 | `scripts/sign_windows.ps1` | `FNS_SIGN_PFX_BASE64` / `FNS_SIGN_PFX_PASSWORD`（CI Secrets 注入）或显式参数 |
| 清单生成 | `scripts/gen_release_manifest.py` | 无 |
| SBOM | `scripts/gen_sbom.py` | 无 |
| 应用侧验签 | `UpdateConfig::public_key_hex`（单钥）/ keyring 多钥按 `key_id` 选择（v2） | 公钥，可入库 |
| 打包缺件 | DMG（应用侧脚本）、NSIS/DEB/AppImage 无统一入口 | — |

## 3. Fenestra.toml `[release]` 段（新增，注释态样例随 `fns init` 模板）

```toml
[release]
targets = ["dmg", "zip", "nsis", "deb", "appimage"]   # 平台子集由运行环境裁剪，未支持项标灰不报错
channel = "stable"                                     # updater 渠道，进清单与 tag 命名
secret_key_ref = "env:FNS_SIGNING_KEY_FILE"            # §5.1 前缀白名单（env:/file:），env: 的值＝私钥文件路径
public_key = "<64-hex>"                                # 应用侧钉扎公钥（status 子命令回读比对）
github_repo = "owner/name"                             # 上传目标；缺省取 git remote 探测
tag_prefix = "v"                                       # tag = <prefix><version>
notarize_profile = "fns-notary"                        # 可选；mac 公证 keychain-profile 名（§5.3）
notes_file = "CHANGELOG.md"                            # 可选；Release 正文
# trust_tier = "simple"                                # 可选；缺省＝"high"＝上面的必填密钥口径（§3.1）
```

- 解析纪律：与 kernel 配置同源（strip_comment/parse_list 判例＝CLI 与 kernel 调用点必须同步改＋互引测试）。
- 缺 `[release]` 段：`fns release` 报 invalid 并打印修复字段清单，不猜默认。

### 3.1 `trust_tier`（WP-11 新增，2026-12-07）

| 取值 | 语义 | 必填件 | 清单产物 |
| --- | --- | --- | --- |
| 缺省或 `high` | 既有口径：全签全验，`fns release` 的硬门一条不动 | `fns-sign` ＋ `secret_key_ref`（§5.1 白名单）＋ 64-hex `public_key` | `manifest-*.payload.json` ＋ `manifest-*.json` 信封 |
| `simple` 且不配 `secret_key_ref` | **keyless 通道**＝与客户端 `SecurityLevel::Simple`（v2 默认档）对齐的零凭据发布 | 仅需 `gh` 与打包件；`public_key` 可整体留空（给了仍须 64-hex） | 只有裸清单 `manifest-*.payload.json`，按设计不产信封 |
| `simple` 但配了 `secret_key_ref` | **不降级**＝「能签就签」，回到 `high` 的全签全验 | 同 `high` | 同 `high` |

- 拼错的 tier（含 `Simple` 这种大小写）一律停手报「取值非法」：静默回落 `high` 等于把无凭据通道悄悄变成有凭据通道，反之亦然。
- 判定式落在 `ReleaseConfig::keyless()`（`tools/cli/src/release_config.h`），解析与校验次序＝`targets → channel → trust_tier → public_key → tag_prefix → secret_key_ref 探测`；keyless 时**跳过** §5.1/§5.2 的引用探测（该探测以「引用存在」为前提）。

## 4. 管线状态机与幂等续传

阶段（每阶段落 marker 到 `.fns-release/<version>/state.json`，重跑跳过已完成且校验通过的阶段）：

```
plan → build → package → sign(binary) → manifest → sign(manifest) → verify → upload-assets → tag → publish-release → status
```

- **远端判等以线上为准**：`upload-assets` 前先列远端 Release 资产，用 GitHub 服务端 `digest` 免下载比对（发布判例卡），同内容跳过重传；同名异内容＝报错停手，不覆盖。
- **tag/资产/清单原子性**：`tag` 与 `publish-release` 之间任何失败，状态表把后续列标红并给出续跑命令；`fns release status` 可独立复查实况（tag 存在？Release 存在？资产数？manifest.sig 可验签？）。
- **未签禁传**：`upload-assets`/`publish-release` 的前置断言＝逐 payload↔信封 经 `fns-sign verify --envelope` 本地通过；**零信封＝未签，上传阶段不可达**。二进制 authenticode/codesign 缺失按 §5.3/§5.4 分级。
- **keyless 分支（WP-11，2026-12-07）**：`trust_tier = "simple"` 且不配 `secret_key_ref` 时，`sign(manifest)` 按设计**如实出声跳过**（不是静默 no-op），`verify` 改核裸清单三件可核事实＝version 与 tag 一致（Q2）＋产物地址一律 `https://`＋payload 非空，回显带「黄列：本通道无清单签名＝无作者性证据」。**上面那条「零信封＝未签禁传」在 keyless 档换成这三件**，两档互不借道：`sign(binary)`／`upload-assets` 的远端判等与 §4 交互门一律照旧，产物证据仍是摘要＋包体签名（＝客户端 Simple 档吃的三件）。
  - 残留反证：keyless 目录里若已有 `manifest-*.json` 信封（上一轮签过名？）＝状态表与产物矛盾，`verify` 必红停手，不吞下别档的残留。
  - 裸清单里的产物地址若非 `https`＝发布侧当场红（客户端 Simple 档无条件要求 TLS，绿在发布侧、红在客户端是不可接受的错位）。
  - `fns release status` 的读侧同步改：无信封且 keyless ⇒ 复查对象换成裸清单（下载 `manifest-*.payload.json` 比 version），并如实打「黄列＝无作者性证据」；非 keyless 时读侧行为逐字不变。
- `--dry-run`：走完 plan→（只读探测：远端 Release/tag 实况、凭据可用性）打印完整计划表，零写操作（对齐 protocol_registration 惯例）。
- **默认安全侧（P6 legacy 规则）**：到达 `upload-assets` 前停等交互确认；`--yes` 跳过（CI 用）；`--dry-run` 全只读。翻默认须晚于真实发布验收且独立成笔。

## 5. 密钥引用口径（专节）

### 5.1 引用文法（`secret_key_ref`）
- **前缀白名单，只支持两种**（2026-12-05 裁决，替换原「三种 + 64-hex 黑名单」）：
  1. `env:VAR` —— 环境变量承载**私钥文件路径**（不是明文值）。CI Secret 注入路径或直接值均可，但要由 VAR 以路径形式表达。
  2. `file:PATH` —— 直接路径（支持 `~`）；指向仓外文件。
- 凡不带 `env:`/`file:` 前缀者——含任何形态的内联明文、以及 `keychain:` 等未来前缀——一律报「前缀不在白名单」并拒绝。**不再按值的形状（64/128-hex）判定是否疑似明文**：形状黑名单在合法路径值上会误判，也挡不住改形的明文，白名单一次覆盖。
- `keychain:SERVICE/ACCOUNT` 的 v2 预留**移除**（需要时在白名单里加前缀即可，不影响现有文法）。
- 私钥永不进 toml、日志、错误文案：错误只打印引用名与状态，不回显解析值。

### 5.2 落地与生命周期
- `fns release` 解析引用得到私钥内容后**物化为临时 hex 文件**（系统临时目录、随机名 `T_fns_sign_*.hex`、`0600`），传给 `fns-sign --key`；**任何退出路径（含失败早退）由 RAII 析构删除**，不留残件。fns-sign 本体不改接口。
- 启动自检＝**入库防泄漏门禁，不调 git**（原「`git ls-files` / 工作树根」判据作废）：git 是否可达、工作树根在哪、路径大小写与符号链接都属跨平台变量，门禁判据不能建在它上面。改为**路径硬编码检查**＝候选路径（`weakly_canonical`）是否落在**项目目录**（toml 所在目录）之内；
  - 落在项目外 → 放行。
  - 落在项目内但被项目 `.gitignore` 规则覆盖 → 放行并打印命中规则（兜底＝用户已明确表达不入库）。
  - 落在项目内且未被覆盖 → 报错停手，修复建议＝把私钥移出项目目录，或在 `.gitignore` 覆盖该路径。
  - `.gitignore` 匹配为**粗粒度子集**（注释、`!` 取反、`dir/` 前缀、根锚 `/pat`、段内 `*`、无斜杠模式按 basename、最后命中者胜出），非完整 gitignore 引擎——它是兜底门禁，精度不足只会更保守，不会放行应拦的路径。
- `fns init` 模板注释同步给出 `.gitignore` 追加示例（`*.key.hex` / `secrets/`）。

### 5.3 macOS 公证与开发者签名
- 沿用既有双路，**不引入第三处来源**：`sign_macos.sh` 的 P12 env 对、`notarize_macos.sh` 的 env 或 keychain-profile。`[release].notarize_profile` 只是把 profile 名从环境变量约定升级为配置声明；env 兜底不变。
- 缺凭据＝**分级降级**：codesign/notarize 缺失 → 该步标记 `skipped(no-credential)` 并进状态表黄列；**清单签名（§5.1/§5.2）不可降级**，缺私钥直接红列停手。

### 5.4 Windows
- 沿用 `FNS_SIGN_PFX_BASE64`/`FNS_SIGN_PFX_PASSWORD`（CI Secrets）或显式参数。本地无证书环境如实走 `skipped(no-credential)` 黄列，**不强求交叉验证**。
- 验收口径保留：Windows 签名路径未在 Windows 真机实测则如实标注，不得以 mac 交叉结果代替。

### 5.5 公钥分发
- `public_key` 是**可入库**的公开材料，v1 **只支持单公钥钉扎**（`UpdateConfig::public_key_hex`，写入应用 `[updater]` 段）。updater 侧的多钥 keyring/`key_id` 选钥（§2 表）**不纳入发布链**：`fns release` 不生成、不校验多钥材料，`status` 只按配置的单个 `public_key` 验签。
- `fns release status` 校验链：线上 `manifest` 信封用配置公钥本地重验签通过；不通过＝红列（版本以线上为准）。另含 Q2 的 tag/清单 `version` 一致性校验。

## 6. 打包归位裁决（吸收 #20）

| 产物 | 归位 | 依据 |
|---|---|---|
| DMG | **收进 `fns package`**（hdiutil＋拖拽布局，收编 mdpad ~40 行） | 「分发者不重写」；mac 段无平台无关性顾虑，脚本已成熟 |
| zip（便携） | `fns package` 直出（CPack 已有能力） | 散装脚本无增益 |
| NSIS / MSI | 沿用 CPack 生成器，`fns package` 只做开关转发 | CI 已验证 |
| DEB / AppImage | 同上；AppImage 收编 `package_appimage.sh` | 脚本已存在 |
| **判据** | mdpad 删应用侧 DMG 脚本后仍能一条 `fns release` 出全资产 | 狗粮即验收 |

## 7. 与 CI release.yml 的关系

- 单一真源（Q4 已裁）：`release.yml` 的手动链步骤改为调用 `fns release --yes`；禁止两套上传/判等逻辑并存。workflow 侧只做凭据注入（§5.4 env）与触发编排。
- （2026-12-06 落地，`70d110c`）按本节口径实现为**默认 off 双通道开关**：仓库变量 `FNS_RELEASE_SINGLE_SOURCE=true` 常规开启，或 dispatch `release_single_source` 单次试产，且仅 `GITHUB_REF_TYPE==tag` 时接管（beta 的 `vX.Y.Z-beta.<run>` tag 由 meta 现场生成，v2 表达不了 ⇒ 继续走 legacy 步骤；Gitee/npm 渠道保留脚本编排，不在 v1 范围）。开启后 publish job 用「state.json 预置续传」两跑制：平台 job 仍产 build/package/sign(binary) 物 → publish job 物化私钥（`RUNNER_TEMP` 0600，项目目录外）＋现场合成 `[release]` toml → 第一跑无 `--yes` 停交互门（零远端写、产清单）→ Compose notes 覆写 → 第二跑 `--yes` 续传发布。publish 终态对等 legacy：stable 发布带 `--latest`。**行为收紧项**：v2 下私钥引用缺失＝assemble 硬停（legacy 是「无 key 照发未签」）；未签清单禁传硬断言（verify 零信封）保持不变且有变异锚。翻默认须独立成笔且晚于实机验收（发布链开关默认 legacy 纪律），手动发布门（job `if`）逐字未动。
- （2026-12-06 新增两层门・**默认安全拦截**）publish 侧此前只有 job 级 `if`（触发面），后果＝推 `v*` tag 那一刻 stable 就真发（latest＋stable 清单，不可逆），中间没有人工核对窗口。现补**层 2 放行面＝Gate 0 步骤**：publish job 在 `download-artifact` 之后、链模式解析／`gen_release_manifest.py`／`fns release`／`gh release`／Gitee／npm 全部之前，检查仓库变量 `FNS_PUBLISH_APPROVE`——**未设或不为 `true` ⇒ 本 job 红在门（门前零清单、零 notes、零发布工程目录＝硬断言，门位置若被后续改动挪到写副作用之后则这一步自己变红）**，同时把四平台产物的 sha256 清单与放行/收手命令写进步骤 summary。真发流程因此变为：推 tag → 四平台构建绿 → publish 停在 Gate 0（远端零写）→ 人工核 digest → `gh variable set FNS_PUBLISH_APPROVE --body true` ＋ 只重跑 publish job（产物走已上传 artifact，不重建）→ 真发 → `gh variable delete` 收门，下一本 tag 恢复默认拦截。门同时覆盖 stable（tag）与 beta（dispatch）两支。
  - **纪律偏离声明**：上一条「翻默认须独立成笔（发布链开关默认 legacy 纪律）」在此**刻意不适用**——旧行为就是无人值守直发，正是要挡的对象，故本门默认＝拦。要翻成默认放行须另笔并写明理由。
  - **实现选型（实测依据）**：个人（非组织）仓的 environment 保护规则不支持评审人——`PUT /repos/{owner}/{repo}/environments/publish` 带 `required_reviewers` 回 **422 `"not permitted keys"`**，唯一可用的 `wait_timer` 又随回读字段 `can_admins_bypass=true` 对管理员可绕过。故真门用仓库变量实现；publish job 仍挂 `environment: publish`（`wait_timer` 设 0），只作部署日志归位与将来仓迁组织后加装真评审人的接口面。workflow 头注释同口径写明。
- （2026-12-06 新增，**默认关**）发版正文机制化＝仓库变量 `FNS_NOTES_MIRROR`。动因是 v0.3.0 轮实测到的两处信息面缺口：①`Compose release notes` 是纯自动拼装、**没有自由文本入口**，「两本 perf 比值门红账／`#31`／`#32`／Windows `-unsigned`」这类如实声明只能发布后由 `gh release edit` 人工补；②Gitee 步正文是硬写的一行标题（`"Fenestra ${VERSION} (${CHANNEL})"`），与 GitHub 侧必然不同源，而镜像站写接口要访问令牌＝开发位无 `GITEE_TOKEN` 时补不上（本轮 Gitee 正文就停在一行标题）。开关开后：Compose 步之后追加版本化文件 `release-notes.d/<tag>.md` 进 `release-notes.md`（GitHub 正文自动含特殊声明），Gitee 步正文改由同一片段供。位置安全性＝该追加步在 Gate 0 **之后**（门前零 notes 的硬断言与门位置反向锚逐字不动）。**边界**：单一真源支（`FNS_RELEASE_SINGLE_SOURCE=true`）的 GitHub 正文真源是 release 工程的 `[release].notes_file`（`tools/cli/src/release_pipeline.cpp:81-91` 解析，指向不存在的文件即 `fail`），两门同开时须把该字段指到同一片段才算四面同源——属 WP-F 后续，本开关不覆盖。**翻默认＝实机验收后另笔**（发布链开关默认 legacy 纪律）。
- （2026-12-06 新增，**仅手动触发**）历史正文补写件＝`.github/workflows/gitee-notes-sync.yml`：把 GitHub Release 线上正文单向同步到 Gitee 同名发行版，专治 `FNS_NOTES_MIRROR` 生效之前已发布版本的旧句（v0.3.0 即此例）。触发面只有 `workflow_dispatch`（输入 `tag`）⇒ 主流水线与发布链零耦合，不存在自动路径；`permissions: contents: read`、同 tag 串行不取消。**有意收窄**：不创建 Gitee 发行版（查不到 id 即红，缺附件的半发布不属本件）、不碰附件／`target_commitish`／`prerelease`，`tag_name` 仅同值回传（实测 Gitee PATCH 缺该字段直接 400 `tag_name is missing`）、GitHub 正文读空即红（绝不退回占位一行，否则会把好正文盖坏）。API 形态沿用 relayup `gitee-mirror.yml` 的已实证写法（`PATCH /repos/{owner}/{repo}/releases/{id}` ＋ `--data-urlencode body=`），令牌同发布链复用 `secrets.GITEE_TOKEN`（缺令牌＝首步显式红，不静默跳过）。本机干跑五路径＋变异锚闭环：正文逐字相同地下发 1 次 PATCH／GitHub 空正文＝零 PATCH／Gitee 无发行版＝零 PATCH／PATCH 非 200＝红且回显响应／线上回读字符数≠GitHub＝红；变异＝整块删去 HTTP 判据后 403 变假绿（证明判据承重）。与上一条的分工＝`FNS_NOTES_MIRROR` 管「新版发版时自动同源」，本件管「事后对齐／补写」，互不依赖。

## 8. 旧入口收编（WP-F）

- `scripts/gen_release_manifest.py`、`sign_macos.sh`、`notarize_macos.sh`、`sign_windows.ps1`、`package_appimage.sh`：`fns release` 首版**继续调用**（编排壳），收编稳定一个版本后加 deprecation 提示，删除按清理逐项确认制。
- （2026-12-06 落地，`4eca438`）deprecation 提示已加：五脚本单独调用时 stderr 打 `[deprecated]`（包工具指向 `fns package`，余指 `fns release --dir <项目根>`；`sign_windows.ps1` 提示为 ASCII-only 以免疫 cp1252 控制台）。契约两侧＝脚本尊重 `FNS_ORCHESTRATION` ＋ CLI 调用点置标记（python/bash/pwsh 三形态），编排调用 stdout 判据不被新行污染；测设双侧防假绿：直接调用面在 `test_cli_release.cmake` 节 12，调用点面在 `test_cli_release_exec.cmake` 场景 2a/2b（旁证文件＋失败回显桩），均变异实测可红。脚本删除仍未执行（清理逐项确认制）。
- README getting-started 打包节 + migration.md 同步；`fns-sign` 接口不动故不在收编清单。

## 9. WP 切分与判据映射

| WP | 交付 | issue 判据 |
|---|---|---|
| B | `[release]` 解析＋`--dry-run`＋`status`（含单测，CLI/kernel 同源互引测试） | dry-run 惯例对齐 |
| C | `fns package` 各产物（DMG 收编） | 判据＝分发者不重写（§6） |
| D | 状态机＋密钥引用（§5）＋digest 判等＋幂等续传 | 断点重跑不重复/残缺；未签清单不上传 |
| E | 真实发布验收环（**等发布词**；showcase 或 mdpad） | 三列全绿＋端到端升级 relaunch；win 签名按 §5.4 口径 |
| F | 旧入口弃用/删＋文档＋定账关账 | 脚本收编＋README/migration 同步 |

## 10. 裁决记录（2026-12-05 用户逐条裁定，本文转「已批准」）

- **Q1**＝`targets` 中当前环境不产出的项（如非 mac 机上的 dmg）：**标灰跳过，不报错**。
- **Q2**＝tag `<prefix><version>` 与清单 `version` 一致性校验**进 `fns release status`**（不一致＝红列）。
- **Q3**＝v1 **不做** `--only <stage>` 单步模式；只保留 `--dry-run` / `--yes`，单步调试靠 `.fns-release/<version>/state.json` 手工续跑。
- **Q4**＝CI `release.yml` 收敛方向＝**workflow 调 `fns release --yes`，单一真源**，禁止两套上传/判等逻辑并存（§7 定稿）。
- **Q5**＝Gitee 镜像状态列 **v1 仅在状态表预留空列**，实装另案。
- §5 密钥引用口径无异议，按原文执行。**［该行已被同日 §10.1 二次裁决取代；归档保留，不删。］**

### 10.1 §5 二次裁决（2026-12-05 晚，用户逐条改写 → §5 正文已按此重写）

用户原文：

> 5.1：只写 env: 和 file:，用"前缀白名单"取代"64-hex 黑名单"，强制 env: 存路径。
> 5.2：临时文件用完即删（0600）；启动自检改为"路径硬编码检查"，用 .gitignore 兜底，不跨平台调 Git。
> 5.3：macOS 双路复用，公证缺失降级黄列，清单签名缺失直接红列。
> 5.4：Windows 走现成 PFX 环境变量，没证书降级黄列，不强求交叉验证。
> 5.5：v1 只支持单公钥钉扎，砍掉 key_id 多钥机制，保留 fns release status 验签。

相对 **WP-B 已实现代码**的落地差分（5.3/5.4 确认原行为，无改动）：

| 裁决 | 作废的原口径 | 代码改动点 |
|---|---|---|
| 5.1 | `keychain:` v2 预留行；`env:` 兼容 128-hex 直接值（`SecretRefState::kValueOk`）；按值形状判「疑似明文入库」 | 枚举删 `kValueOk`；`probe_secret_ref`＝纯前缀白名单（非白名单一律 `kBadRef`）；`SecretKeyFile::prepare` 只把引用解析成路径，文件**内容**仍校验 128-hex |
| 5.2 | `git rev-parse --show-toplevel` 定工作树根＋`git ls-files` 判仓内；「仅加 .gitignore 不解除门禁」 | 删 `worktree_root()`；`probe_ref_path` 锚点＝**项目目录**（toml 所在目录，`weakly_canonical`）；新增 `path_covered_by_ignore_file`（`cli_common`，粗粒度子集）作为兜底放行；错误文案不含值 |
| 5.5 | 文档暗示发布链会消费多钥 keyring | `status`/`verify` 只用 `[release].public_key` 单钥验签（实现即此，文档收口） |

判据影响＝WP-B 的 `cli_release` 用例须同步改：`env:` 的值改为私钥文件路径；「128-hex 形态」断言删除（改为白名单外任意值被拒）；「仓内」断言改为项目目录锚点，并新增 `.gitignore` 兜底放行用例。

## 11. CI 绿账台账（定账记录，含边界）

> 记法纪律：绿账必钉 40 位 sha ＋ 必写明**验证面**（哪个平台/哪条 run 集）。禁止以「全绿」二字脱离边界流传；
> 后续任何引用「基线全绿」的地方，须同时复述该行的边界列。判据来源＝per-job API 明细
> （`actions/runs/<id>/jobs`），Skipped ≠ Passed。

| sha | 日期 | run 集 | per-job 结果 | 验证面 | **边界（未包含）** |
|---|---|---|---|---|---|
| `a34037b64def99150113871391ff6f3d96ef164b` | 2026-12-05 | CI #47510911712 · docs #47510909668 · Release #47510909683 | 3 条 run 全 `completed/success`，无 skipped、无红（CI 7 job＋Release 5 job＋docs） | **macOS/Linux 面**＋Windows 二进制构建面（Release-windows 编译/资产） | **不含 Windows 发布执行链验证**：该 sha 下 `cli_release_exec` 仍按「非 WIN32」注册，Windows 上没有跑过这条用例；同轮 Win200 真机移植时撞出产品红（`stage_manifest` 用 `where python3` 判存在，Store 应用执行别名恒在 PATH 但执行退 9009），根修随后续 sha 另行定账 |
| `4d82027ad9fbac191368680c0216772367600607`（annotated tag `v0.3.0`，tag 对象 `c1e080752c004a028d32f7428ba6318e9e8d99ec`） | 2026-12-06 | push 面：CI #47647852059 · docs #47647851971 · Release #47647852197；tag 面：Release #47649229511（attempt=2） | CI **7/7 success**（含 `perf (windows-2022)`）＋docs deploy success＋push 轮 Release 四构建 job success 且 **publish=`completed/skipped`**；tag 轮 publish＝**step5 Gate 0 `completed/failure`**（清单生成与四处远端写全 `completed/skipped`）→ 设 `FNS_PUBLISH_APPROVE=true` 后 `gh run rerun --job` 的新实例 `146086898035` 全链 `success` | **发布链端到端（stable 真发）**：GitHub Release `471180450`＝10 资产、`releases/latest`→v0.3.0、`target_commitish` 钉本 sha、四件二进制服务端 `digest` 与本地 `shasum -a 256` 复算逐字相同；Gitee `1415695`＝12 资产（10＋自动源码档 2），四件重新下载后 sha256 与 GitHub 逐字相同；npm `@fenestra-js/client@0.3.0`（`dist-tags.latest=0.3.0`，publish time `2026-12-06T12:53:10Z`）；stable mac 清单 payload 解码＝`version:0.3.0 / release_seq:236 / channel:stable / sha256:9e9162ff… / size:589942` | **不含 Windows Authenticode**（`FNS_ATS_*`／`FNS_SIGN_PFX_*` 凭据缺位，资产带 `-unsigned`＝预期兜底）；**不含 mac 包内 CLI 可运行性**＝`fenestra#32`（`bin/fns`／`bin/fns_plugin_host` 硬引 homebrew `libzstd` 绝对路径且未随包，Hardened Runtime 库校验拒载；v0.2.1 同状非回归）；**不否证两本 perf 比值门红账**（`4c088bd`／`4cc9f0b` 仍在册，见 `docs/perf-gate-history-median.md` §6／§6.1；本行绿＝同一 sha 的自然样本，不覆写红账）；**包内版本字段失真另立 `fenestra#33`**（`CPACK_PACKAGE_VERSION "0.1.0"` 硬写⇒linux tar 顶层目录 `Fenestra-0.1.0-Linux/`、windows 便携 zip `Fenestra-0.1.0-win64/`）；`soak-nightly` 履历仍记「未跑」 |

- **本行为 a34037b 的定账封口**：这笔干净基线＝WP-B/C/D 代码＋§5 二次裁决 docs 落地后的 macOS/Linux 全链绿。
- **Windows 执行链绿账另开一行**：判据＝Windows 注册的 `cli_release_exec` 在 CI Windows runner 与 Win200 真机
  双双 Passed（含交互门停止断言），钉新 HEAD；在该行写下之前，不得据 a34037b 推断 Windows 执行链已验证，
  亦不得发版。
- **未注册 ≠ 通过（Windows 面专用口径）**：`cli_release_exec` 用 `if(TARGET fns-sign)` 守卫注册，而 CI 的
  第一次 ctest（`ci.yml` windows job 的 `build`）**未开** `FENESTRA_ENABLE_UPDATER`，该用例在其中根本不存在；
  唯一覆盖点＝带 `-DFENESTRA_ENABLE_UPDATER=ON` 的 `build-pack` 那一次 ctest。故 Windows 绿账只认
  run 级日志里的 `cli_release_exec ... Passed` 行，不认 job 的 `success` 结论。

- **Gate 0 的验收账（v0.3.0 轮首次 live）**：推 `v*` tag 后 publish job 红在 `5. Gate 0`（红在步骤而非 job 被跳过，
  这样才能单独 rerun），同轮 GitHub／Gitee／npm 三处零写（`release not found`／releases 列表按 tag 0 命中／
  `dist-tags.latest` 仍旧版）＝「门前零远端写」那条反向锚在真发链上兑现，不只是 YAML 静态读。放行配方＝
  `gh variable set FNS_PUBLISH_APPROVE --body true` ＋ `gh run rerun <run> --job <publish job id>`；
  发完**必须** `gh variable delete FNS_PUBLISH_APPROVE` 收门（不收＝下一本 tag 又回到自动直发），
  回读判据＝`gh variable list` 只剩非发布类变量。
- **重跑的判读坑**：`gh run rerun --job` 会**另开一个新 job id**，旧实例永久保留 attempt-1 的步骤历史
  （旧实例仍显示 step5 failure＝正常残像，不是「门没放行」）；判定放行结果必须读新实例的 `steps[]`。
  步骤明细端点＝`GET /actions/jobs/<job_id>`（`/actions/runs/{run}/jobs/{job}/steps` 恒 404）。
- **镜像站正文的边界**：`Compose release notes` 步骤是纯自动拼装、无自由文本入口，如实段靠发布后
  `gh release edit` 追加；Gitee 侧写接口需访问令牌，**本仓开发位无 `GITEE_TOKEN`**（令牌只存在于 CI secrets，
  值不可读）⇒ Gitee Release 正文若需与 GitHub 对齐，只能由持票会话或网页人工粘贴，不得据「GitHub 已补」
  推断镜像正文同步。

- **2026-12-06 追记（此边界已闭合）**：Gitee v0.3.0 正文已通过手动同步补齐＝**2560 字符**（GitHub 线上 2561，
  差一个尾换行；五锚逐字命中＝`4c088bd`／`#31`／`#32`／`-unsigned`／`release_seq：236`；12 件资产与 `tag_name`
  原样未动）。通路＝本仓新增 dispatch-only 件 `.github/workflows/gitee-notes-sync.yml`（真源取 GitHub Release
  正文，只 PATCH `body`/`name`/`tag_name`，不建发行版、不传附件），run `47657538907` 四步全绿；首跑
  `47657415346` 红在 `400 tag_name is missing`＝**守卫拦在写之前、远端零写**，形状根修随 `9aa817f`。
  ⇒ 上条「只能人工粘贴」在有 CI 令牌可借的今日形态下已不是唯一选项；但 `FNS_NOTES_MIRROR` 仍默认关
  （vars 实测只剩 `FNS_WINDOWS_NSIS`），下版要自动同源仍须**提前写** `release-notes.d/<tag>.md`（不写＝按设计
  降级为 Compose 自动段，不红），且 beta 的现场生成 tag 名拿不到追加段。

### 11.1 Windows 执行链移植（2026-12-05 晚，用户裁「按建议全处理」）

| sha | 日期 | 面 | 判据 | 边界 |
|---|---|---|---|---|
| `3e33c58bc1e9aa5fea862650f6837572a058147e` | 2026-12-05 | **Windows 发布执行链（真机）** | Win200（12600K，MSVC）`ctest -R cli_` 7/7，其中 `cli_release_exec` 18.91s 全链跑到 `status` 绿（交互门停手／续传／digest 判等／未签禁传／私钥不留残件均在 Windows 面生效）；证据 `docs/evidence/fns10-win-stub-20261205/` | **CI Windows runner 定账在途**，本行只封真机；mac 同笔 7/7 已回归 |

移植过程中撞出的两处产品红（均为 Windows 独有，mac/Linux 不可见，已随本笔根修）：

1. `stage_manifest` 以 `tool_on_path("python3")` 判解释器存在＝Windows 上恒真（Microsoft Store 应用执行
   别名在 PATH），实际执行退 **9009** 且永远落不到 `python` 兜底。判据改为「在 PATH 上 **且** 跑通
   `-c print(1)`」才选中。
2. `cmd /c` 对「首字符是引号」的命令串剥掉首尾两个引号，程序名尾巴留一个残引号＝`ERROR_INVALID_NAME`，
   **子进程根本不启动**（真机特征＝回显是 GBK 码页的 cmd 错误行，而非被调程序自己的 ASCII 输出）。
   命中 5 处构造点：`package_command`、`build`（`rel_quote(ctx.self)`）、`sign(manifest)`、`verify`
   （`rel_quote(ctx.signer)`）、`status` 清单复查（`release.cpp` 手拼引号）。集中式修于
   `proc.cpp::spawnable()`＝仅当命令串以引号开头时整串再包一层；首 token 未加引号的既有绿路径
   （`pwsh -File`／`set X=&&`／`git -C`／`certutil`／`where`）一字未动。

判修三（测试桩自身，非产品）＝PowerShell 变量名**大小写不敏感**：`$A`（assets 目录）被同区块的
`$a = @($args)` 覆盖成数组，`$T`（tag 清单文件）被 `$t`（解析出的 tag 名）覆盖，表现为 upload 报
`Destination` 类型转换失败、download 拼出相对路径。桩内一律改用不相交的名字并全量扫描冲突。

### 11.2 digest 面第三层根因＝桩摘要 cmdlet 随环境缺失（2026-12-05 夜，`488eade` 自诊断哨兵实锚）

| sha | 日期 | 面 | 判据 | 边界 |
|---|---|---|---|---|
| `9b63422d22fe9128b5b3cfecdb99b0c346bd6ded` | 2026-12-05 | Windows 发布执行链（真机，新桩 certutil 摘要） | Win200 `D:\fns10f`＝`488eade` 树＋同步本笔 `scripts/test_cli_release_exec.cmake`（无 C++ 差异），`ctest -C Release -R cli_release_exec` **Passed 26.75s**；另单测 `HexOf`＝certutil 主路对 `fns-digest-probe` 产出 `fb4c2b87…`＝本机 `shasum -a 256` 独立值，VALID/MATCH/EXPECT 全 True；证据 `docs/evidence/fns10-win-stub-20261205/win200-9b63422-ctest-cli.log` · `…-hexof-probe.log` | **CI Windows runner 面仍未定账**（被下述 configure 红遮住，非本笔判据） |

哨兵兑现＝`488eade` 埋的产生侧自诊断在 CI windows 直接吐出真因：

```
fns: upload-assets: 远端 digest 格式无法解析（预期 sha256: 前缀，§4：不覆盖，停手）
name=stub-linux-9.9.9.zip raw=digest-fail:stub-linux-9.9.9.zip:The term 'Get-FileHash' is not
recognized as the name of a cmdlet, function, script file, or operable program.
```

三层链至此收口：**①`python3` Store 别名退 9009 → ②`cmd /c` 剥首尾引号 → ③桩摘要 cmdlet 缺失**。
第③层是**测试桩对 PowerShell 模块自动加载的隐依赖**，不是产品码——`cli_release_exec` 上 Windows 的
第一笔（`3e33c58`）在 Win200 真机绿、在 hosted runner 红，症状同为「digest 面拿不到摘要」。
根修＝`HexOf` 改 **certutil 主／Get-FileHash 后备**（certutil 是系统 exe，且与产品
`release_remote.cpp::local_sha256` 同口径），两路皆失仍落 `digest-fail:` 哨兵，永不再伪装成半发布冲突。

- **`488eade` 的产品侧格式守卫已 mutation 实测**：删守卫 ⇒ mac `cli_release_exec` 在 `:404`
  `[chain_bad] output lacks marker /远端 digest 格式无法解析/` 红；还原＋`touch` ⇒ `cli_` 7/7。
- **CI 面在 `9b63422` 全 job 早退红＝与执行链无关的 configure 阻塞**：`d43ccbc` 往 `CMakeLists.txt:1361`
  加了 `add_executable(system_showcase examples/system_showcase/main.cpp)` 却漏 `git add` 该源文件，
  干净检出（`git archive HEAD`）configure 即 `Cannot find source file` 红，CI 各 job 停在 ~150 行的
  配置步（无 ctest 输出）。判据教训＝**引用路径必须核 tracked**（工作树里有、仓里没有＝本地全绿而 CI 全红）。
  并行会话已自行补提 `2754735`。**故 Windows CI 绿账须以包含 `2754735` 的已推 HEAD 重开**，
  `9b63422` 两本 run（CI #47522027786 · Release #47522027815）不作数、不写绿。
- **`async_ipc` 间歇红（非本链，仅锚定不阻断）**：同一断言对 `:202 / :204`（`timed->type == Error`／
  payload `{"code":"timed_out"}`，而 `:203 id == 12` 过）已出现**三处**＝`6ee7ef2`、CI@`3c49ba6`、
  Release@`488eade`（第三处本轮直读 per-job 日志实锚），均 macos job；`9b63422` 批**未新增**锚点
  （该批 macos job 停在 configure，根本没跑到 ctest）。**未能在本机复现**＝40 个 `yes` 过载 × 30 轮原用例 0/30；把
  deadline 收到 1ms 让 timer 与 handler 只差 1ms 亦 0/30。最合理解释＝CI 上 timer 线程被饿过 handler
  睡眠（`finish()` 在任务未终结时不复查 deadline，迟到的成功结果便赢过时限），但该机制**未证明**，
  故本轮**不提任何内核改动**（曾写的 `finish()` deadline 复查在两组对照实验里都不改变结果，已回退）。
  Windows/Linux 面结论不受此行影响。

### 11.3 keyless 通道落地（2026-12-07 · WP-11，本地账）

| sha（提交前以树内容为准） | 日期 | 面 | 判据 | 边界（未包含） |
|---|---|---|---|---|
| 码笔 `3fd4b73`（本地未推） | 2026-12-07 | **macOS/Linux 本机面的发布链 keyless 通道** | 全新树 `build-wp11`（`FENESTRA_ENABLE_UPDATER=ON` ＋ `FENESTRA_ENABLE_SIGN=ON`）`ctest` **114/114**；`cli_release` Passed（含 §3.1 的 5 条 tier 用例 `:387-409`）；`cli_release_exec` Passed（含 keyless 的 10/11/12/13/14 五条 `:826-926`，全部经 gh/git 桩＝远端零写）；三门禁 `check_line_limit` OK／`format.sh --check` rc=0／`check_docs_i18n_parity` OK；七把变异锚 K1–K7 逐把落红＋还原后回绿（日志 `/tmp/wp11-mut.log`） | **CI 定账未收**（未推、未取 per-job 明细）、**未跑真机 Windows 面**、**未做任何 dispatch/tag/发版**；CI 的 `windows` job 第一次 ctest 未开 updater 门⇒该面根本不注册这两条用例（§11「未注册 ≠ 通过」口径同样适用本笔）；五态 ctest 计数不变（88/112/114/99/125＝本笔未增删用例，只扩了两条既有脚本） |

本轮三条判例（后续在同一条链上动手前先读）：

1. **CMake 字符串夹具的两个静默吞参数坑**：`write_fixture(NAME x "a" "b")` 里第二个串被当成多余 argv **无声丢掉**
   （症状＝CLI 报 `release.targets 为空`），`set(V "a" "b")` 则是 CMake 列表、下游展开成 `a;b`（症状＝CLI 报
   `line 6: release.;targets: 未知键`）。夹具的整段 TOML 必须**一个变量一条串**；`MATCHES` 里的引号要写 `\"`，
   多剥一层（`\\"`）会让引号提前闭合——**CMake 那三行 "Argument not separated from preceding token by
   whitespace" 告警必须当红读**，不能只看 `ctest` 的 rc。
2. **变异锚的 `.o` 时间戳坑（本轮 K4 首跑假绿复现）**：还原后再削同一文件，若 `touch` 的时间不晚于上一轮
   还原构建产出的 `.o`，`cmake --build` 会判「无需重编」＝**削了源码但跑的是旧二进制**，表现为「刀没生效」的假绿。
   固定手法＝每次落刀/还原都用 `touch -t $(date -v+30M …)` 推到未来，并在构建日志里 grep 到
   `release_trust.cpp.o` 这一行才算刀落上；本轮 K4 按此重跑后独立复现红（`cli_release_exec` 红因命中
   `chain_kbadv` 的 Q2 断言），并另以手工直调 CLI 二次确认。
3. **两档互不借道是可测的**：keyless 的正向锚之外必须留反证对——残留信封（`chain_keyres`）拦「别档的产物被
   静默接受」，植入清单的同形正向对照（`chain_kok`）钉住「版本/http 两条红确实由值触发」而非夹具路径不通。

本轮一条观测（不改断言、只落账）：`build-wp11` 首轮 `ctest -j 6` 唯一红＝**#112 `e2e_async_ipc`（SIGTRAP）**。
定性三连＝同树单跑 5/5 绿；紧接两次同参 `-j 6` 全量 114/114 绿；本笔**未碰任何内核／平台码**（diff 只在
`tools/cli/**`＋`CMakeLists.txt:100-101`＋两条既有测试脚本）。用例经 `fns_add_e2e_test`（`CMakeLists.txt:1690`，
调用点 `:1730`）注册、`TIMEOUT 120`＋`FNS_STRICT_CSP=1`，与既有 mac 面 e2e 计时竞速同类（§11 已知档与
#25 测设账同族）。按口径记为**并发负载下的间歇观测**，不当产品红、也不据此称门已修；后续多轮采样前
勿放宽该用例断言。




> **2026-12-06 勘误（翻根）**：本稿写作时根 `README.md` 即中文全册手册；现根 `README.md` 为英文落地页（提交 `5a1cca3`），
> 手册在 `README.zh-cn.md`。本稿内不带行号的 `README` 引用按此理解；带行号的锚按两段位移换算（684 行逐行实测）：原行号 ≤ 396 → 现文 = 原 − 10（手册头部英文摘要块删除所致）；原行号 ≥ 397 → 现文 = 原 − 8（#10 WP-F 在「发布与代码签名」章追加 2 行）。
> 旧第 17 行起逐行对齐，684 行仅 3 处不符＝被改写的「文档」英文入口行、旧 447 行（#10 WP-F 重写）与旧 695 行（许可笔 Apache-2.0→MIT）。个别锚在翻根前已随手册正文增长而漂移，引用前回 `README.zh-cn.md` 现文核对。
> 历史段落不改写，仅本条追加。
