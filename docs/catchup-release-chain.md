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
- 不改清单格式：沿用独立 `manifest.sig` 信封结论（lin-notes 签名信封条目），不做内嵌签名 JSON。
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
secret_key_ref = "env:FNS_SIGNING_KEY_FILE"            # §5 密钥引用口径；禁内联明文
public_key = "<64-hex>"                                # 应用侧钉扎公钥（status 子命令回读比对）
github_repo = "owner/name"                             # 上传目标；缺省取 git remote 探测
tag_prefix = "v"                                       # tag = <prefix><version>
notarize_profile = "fns-notary"                        # 可选；mac 公证 keychain-profile 名（§5.3）
notes_file = "CHANGELOG.md"                            # 可选；Release 正文
```

- 解析纪律：与 kernel 配置同源（strip_comment/parse_list 判例＝CLI 与 kernel 调用点必须同步改＋互引测试）。
- 缺 `[release]` 段：`fns release` 报 invalid 并打印修复字段清单，不猜默认。

## 4. 管线状态机与幂等续传

阶段（每阶段落 marker 到 `.fns-release/<version>/state.json`，重跑跳过已完成且校验通过的阶段）：

```
plan → build → package → sign(binary) → manifest → sign(manifest) → verify → upload-assets → tag → publish-release → status
```

- **远端判等以线上为准**：`upload-assets` 前先列远端 Release 资产，用 GitHub 服务端 `digest` 免下载比对（发布判例卡），同内容跳过重传；同名异内容＝报错停手，不覆盖。
- **tag/资产/清单原子性**：`tag` 与 `publish-release` 之间任何失败，状态表把后续列标红并给出续跑命令；`fns release status` 可独立复查实况（tag 存在？Release 存在？资产数？manifest.sig 可验签？）。
- **未签禁传**：`upload-assets`/`publish-release` 的前置断言＝`manifest.sig` 本地 `fns-sign verify` 通过；二进制 authenticode/codesign 缺失按 §5.5 分级。
- `--dry-run`：走完 plan→（只读探测：远端 Release/tag 实况、凭据可用性）打印完整计划表，零写操作（对齐 protocol_registration 惯例）。
- **默认安全侧（P6 legacy 规则）**：到达 `upload-assets` 前停等交互确认；`--yes` 跳过（CI 用）；`--dry-run` 全只读。翻默认须晚于真实发布验收且独立成笔。

## 5. 密钥引用口径（专节）

### 5.1 引用文法（`secret_key_ref`）
- 支持三种，解析顺序即书写顺序：
  1. `env:VAR` —— 环境变量的值＝私钥 hex 文件路径（CI Secret 注入文件路径或直接值均可由 VAR 承载，**约定为路径**，非明文）。
  2. `file:PATH` —— 直接路径（支持 `~`）；指向仓外文件。
  3. （v2 预留，不实现）`keychain:SERVICE/ACCOUNT` —— mac Keychain / Windows 凭据管理器。
- **禁内联**：toml 字段值若是 64-hex 形态（无论长短）→ 报「疑似明文私钥入库」错误并拒绝。私钥永不进 toml、日志、错误文案（错误只打印引用名，不打印解析值）。

### 5.2 落地与生命周期
- `fns release` 解析引用得到私钥内容后**物化为临时 hex 文件**（0600、随机名、`T_`前缀于系统临时目录），传给 `fns-sign --key`；阶段结束（含失败路径）删除临时文件。fns-sign 本体不改接口。
- 启动自检＝**入库防泄漏门禁**：解析出的私钥路径若落在 `git ls-files` / 本仓工作树内 → 报错（修复字段建议 `.gitignore` 或移出仓）。`fns init` 模板注释里同步给 `.gitignore` 追加示例（`*.key.hex` / `secrets/`）。

### 5.3 macOS 公证与开发者签名
- 沿用既有双路，**不引入第三处来源**：`sign_macos.sh` 的 P12 env 对、`notarize_macos.sh` 的 env 或 keychain-profile。`[release].notarize_profile` 只是把 profile 名从环境变量约定升级为配置声明；env 兜底不变。
- 缺凭据＝**分级降级**：codesign/notarize 缺失 → 该步标记 `skipped(no-credential)` 并进状态表黄列；清单签名（§5.1）**不可降级**，缺私钥直接停。

### 5.4 Windows
- 沿用 `FNS_SIGN_PFX_BASE64`/`FNS_SIGN_PFX_PASSWORD`（CI Secrets）或显式参数。本地无证书环境如实走 `skipped(no-credential)` 黄列；issue 验收判据据此保留「Windows 签名路径未实测则如实标注，不得以 mac 交叉结果代替」。

### 5.5 公钥分发
- `public_key` 是**可入库**的公开材料：写入应用 `[updater]` 钉扎（`UpdateConfig::public_key_hex`）或多钥 keyring（`key_id` 选钥，v2）。
- `fns release status` 校验链：线上 `manifest.sig` 用配置公钥本地重验签通过；不通过＝红列（版本以线上为准）。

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

## 8. 旧入口收编（WP-F）

- `scripts/gen_release_manifest.py`、`sign_macos.sh`、`notarize_macos.sh`、`sign_windows.ps1`、`package_appimage.sh`：`fns release` 首版**继续调用**（编排壳），收编稳定一个版本后加 deprecation 提示，删除按清理逐项确认制。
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
- §5 密钥引用口径无异议，按原文执行。
