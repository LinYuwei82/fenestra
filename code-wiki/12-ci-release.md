# 12 CI 与发布链（.github/workflows）

> 工作流目录现有 **7 个文件**（行数实测）：`ci.yml`（365）、`release.yml`（759）、`docs.yml`（19）、`fuzz-nightly.yml`（101）、`updater-back-nightly.yml`（82，更新器 v1 归档的三平台全跑入口＝v2 重建 WP-4 新增）、`soak-nightly.yml`（171，#12 长跑车道）、`gitee-notes-sync.yml`（118，发布正文镜像的 dispatch-only 运维件）。凭据口径真源：`README.zh-cn.md`「发布与代码签名」+ `docs/catchup-release-chain.md`。

## 1. ci.yml（push main + pull_request，`ci.yml:6-9`）

| 任务 | runner | 内容 |
| ---- | ---- | ---- |
| `windows` | windows-2022 | 固定 `SOURCE_DATE_EPOCH` → VS17 2022 x64 configure → build → ctest → **`fns-gen --check`**（`examples/commands.h`→`generated` 与 `demo_commands.h`→`generated/demo` 双查漂移）→ 第二配置目录 `build-pack -DFENESTRA_ENABLE_UPDATER=ON -DFENESTRA_ENABLE_UPDATER_BACK=ON -DFENESTRA_ENABLE_SIGN=ON`（`ci.yml:45-46`，v2＋备用档＋签名工具同树跑＝裁决 E 的缓冲窗实证）+ ctest → `test_windows_signing.ps1` 自签往返 → 有 ATS/PFX secrets 才 `sign_windows.ps1` → `cpack -G ZIP`（无凭证改名 `*-unsigned.zip`）→ zip 必含 `*/bin/fns_plugin_host.exe` → artifact |
| `unix` | 矩阵 [ubuntu-24.04, macos-latest]（:94-97） | apt 依赖（gtk-3/webkit2gtk-4.1/libsecret/curl/sqlite/zstd/x11/xrandr/xvfb）→ `-DFENESTRA_ENABLE_UPDATER=ON -DFENESTRA_ENABLE_SIGN=ON`（`ci.yml:125-133`，WP-6 口径＝v2 进常规矩阵、备用档不上 unix；Linux 另加 SQLITE）→ ctest → macOS codesign+notarize（`ditto` zip）→ `cpack -G TGZ`（unsigned 回退）→ tar 必含 `/bin/fns_plugin_host` |
| `perf` | 矩阵 [ubuntu-24.04, windows-2022] | `FENESTRA_ENABLE_BENCH=ON` + `FNS_BENCH_BUDGET=off` → 3 轮 `fns_bench` → `check_binary_size.py 3145728` → `bench_history.py --tolerance 0.30 --baseline-window 10 --block-regression`（判据见 [11 §2](11-testing-quality.md)）→ 上传 history |
| `bench-history` | needs: perf，仅 push/dispatch（`permissions: contents: write`） | 合并/去重/排序 jsonl → 推专用分支 `bench-history` |
| `quality` | **ubuntu-26.04** | clang-tidy + pip `clang-format==21.1.8` → `format.sh --check`、`check_line_limit.py`、`test_bench_history.py`、`gen_sbom.py`、`bash -n` + AppImage `--stage-only`、clang-tidy 覆盖 `src/kernel/` 与 `src/platform/(null|linux)/`（排除 `_win32.cpp`）。选 26.04 根因：Ubuntu 24.04 的 clang-tidy 18 受 `__cpp_concepts` 门遮蔽 C++23 `<expected>`（改 ubuntu-26.04 + 动态 `libclang-rt-${major}-dev`，判例留档） |

## 2. release.yml（手动门后的发布链）

触发：`push: tags ['v*']` + `push: branches [main]` + `workflow_dispatch`（inputs `publish`、`windows_nsis`）；`permissions: contents: write`；`concurrency: release-<ref>` 不取消在跑。

- **publish 作业硬条件**：`(push && tag) || (dispatch && publish=='true')` —— **推 main 不再自动切 beta**（门笔 `2fb9d98`；门在被推的树里生效）。
- `meta`：tag→stable 原 tag；dispatch+publish+main→`vX.Y.<patch+1>-beta.<run_number>`（prerelease）；semver 校验。
- `windows/macos/linux`：各自 pin `SOURCE_DATE_EPOCH`、`-DFENESTRA_ENABLE_UPDATER=ON -DFENESTRA_ENABLE_UPDATER_BACK=ON -DFENESTRA_ENABLE_SIGN=ON`（:139/:252/:333，Linux 加 SQLITE）、build+ctest、有凭证才签名/公证、打包；**NSIS 步骤受 `vars.FNS_WINDOWS_NSIS == 'true' || inputs.windows_nsis == 'true'` 门控**（默认关闭＝行为与旧版一致仅 zip；开启后清单里 Windows 安装器条目指向 NSIS `.exe`）；输出 signing/notary 状态；上传 artifacts。
- `publish` 步骤：build `fns-sign`（**只在 `build-sign` 开 v2＋sign，不开 BACK**：:481-483）→ `gen_release_manifest.py --assets dist --out-dir manifests --version --release-seq --channel --base-url --notes --signer` → 组装 notes → `gh release create/upload --clobber`（3 次退避重试）→ 可选 Gitee API（无 `GITEE_TOKEN` 跳过并 warning）→ **npm 发布仅 stable**（`release.yml:475-496`：`npm version --allow-same-version` → `npm publish --access public`，`npm view` 预判幂等）。

### 产物与清单体系

三平台统一命名 `Fenestra-<version>-<platform>`（`windows-x64.zip` / `macos.zip` / `linux-x64.tar.gz`；缺签名凭证追加 `-unsigned`）。**v2 起每个 Release 只出一份清单**（旧的每平台两份形态已随更新器重建作废，`:16` 那句"不改清单格式"见 `docs/catchup-release-chain.md` 的 2026-12-07 勘正）：

- `manifest-feed.json`：Ed25519 签名信封，payload 身份＝`schema: 2` + `format: "fns-v2"`，`files[]` 覆盖全平台全部产物（同平台可安装形态排在前＝客户端取首个匹配的定序契约）；
- `manifest-feed.payload.json`：签名前原始 payload（审计用）。

stable 客户端固定地址 `releases/latest/download/manifest-feed.json`（latest 只指正式版）；beta 用对应 tag 资产地址。`release_seq`＝运行号（单调递增，`0` 保留为本地未发版哨兵）。

## 3. 签名凭据矩阵（Secrets，缺失即"就绪即生效"降级不阻断）

| 域 | Secret / Variable | 说明 |
| ---- | ---- | ---- |
| Windows Authenticode | `FNS_SIGN_PFX_BASE64` + `FNS_SIGN_PFX_PASSWORD`（或 Azure Artifact Signing 路径，`sign_windows.ps1` 优先 Trusted Signing） | 缺→`FNS_SIGNING_STATUS=unsigned` |
| macOS | `FNS_MACOS_SIGN_P12_BASE64` / `_PASSWORD` / `FNS_MACOS_SIGN_IDENTITY`（可选） | 缺→产物 `*-unsigned` |
| macOS 公证 | `FNS_NOTARY_APPLE_ID` / `FNS_NOTARY_PASSWORD` / `FNS_NOTARY_TEAM_ID` | 缺→只跳公证 |
| 更新清单 | `FNS_UPDATE_SIGNING_KEY`（128-hex Ed25519 私钥） | 缺→仍出 payload 但跳签名；当前项目公钥 `f091ff95…8eeaba`（`README.zh-cn.md`），轮换需把新公钥加进应用内 `Keyring`（v1 归档档才是 `public_key_hex` 单钥） |
| Gitee 镜像 | `GITEE_TOKEN` + Variables `GITEE_OWNER`/`GITEE_REPO`（默认 `lin-yuwei168/fenestra`） | 缺→warning 跳过 |
| npm | `NPM_TOKEN`（仅 stable；未配置时 warning 跳过，GitHub Release 不受影响） | — |

`fns-sign` 无 keygen（密钥离线生成）；本地自测链 `scripts/test_windows_signing.ps1`（临时自签证书，签名者指纹匹配即视为链路可用）。

## 4. 与 CLI 发布链的关系（`fns release`）

`.github/workflows/release.yml` 目前仍走既有步骤（编排壳），`fns release`（[06 §7](06-cli.md)）复用同一批 scripts（`gen_release_manifest.py`/`sign_macos.sh`/`notarize_macos.sh`/`sign_windows.ps1`/`package_appimage.sh`）。收敛为「workflow 只注入凭据 + 调 `fns release --yes`」属**另行翻默认**项，未发生；新增发布链开关默认走旧行为（如 NSIS 门）。

**发布侧 keyless 档（WP-11，2026-12-07）**：`[release] trust_tier = "simple"` 且**不配** `secret_key_ref` ⇒ `sign(manifest)` 按设计不产出信封，`verify` 改核裸清单三件（payload 存在／残留信封红／`version` 与 tag 一致）＋产物地址全 `https`，详见 [06 §7.5](06-cli.md)。边界如实记：**CI 侧今天仍只跑既有默认档**——`grep -rn trust_tier .github/workflows/`＝0 命中，workflow 从不写 `[release]` 段（应用侧 `Fenestra.toml` 才写），所以 keyless 通道目前只有本机执行链夹具（`scripts/test_cli_release*.cmake` 的用例 10–14／17a–17e）与七把变异锚的账，**没有 CI 面与 Windows 真机面**，翻发布默认或把它接进 workflow 之前不得称「已验」。

## 5. docs.yml、fuzz-nightly.yml 与其余夜间／运维件

- **docs.yml**：触发 `docs/**`、`mkdocs.yml`、自身；python 3.13 + `pip install mkdocs-material`；**先 `check_docs_i18n_parity.py` 再 `mkdocs gh-deploy --force --strict`**（`pymdownx.snippets check_paths` 让缺片段直接构建失败；`exclude_docs: acceptance-*.md`）。站点 <https://linyuwei82.github.io/fenestra/>。
- **fuzz-nightly.yml**：cron `17 3 * * *` + dispatch（input `max_total_time` 默认 3600）；矩阵 [ubuntu-26.04, macos-latest]；Linux apt clang + 动态包名 `libclang-rt-${major}-dev`，macOS `brew install llvm`（Apple clang 无 fuzzer 运行库）；`-DFENESTRA_BUILD_TESTS=OFF -DFENESTRA_ENABLE_FUZZING=ON`；只建 `fns_frame_fuzz`；`tests/fuzz/seeds/*` 作初始语料；参数 `-max_len=8192 -rss_limit_mb=4096 -artifact_prefix=fuzz-crash-`；失败上传 crashers、总是上传语料。
- **updater-back-nightly.yml**（v2 重建 WP-4，#28 Q4 裁「常规矩阵只留 windows build-pack 一档，另留全跑入口」）：cron `23 4 * * *`（`:9-10`）+ dispatch（input `build_config`，默认 `Release`，`:11-16`）；矩阵 [ubuntu-24.04, macos-latest, windows-2022]（`:22-23`）、`timeout-minutes: 90`（`:25`）；configure **只开备用档门**（`-DFENESTRA_ENABLE_UPDATER_BACK=ON`，`:43-50`＝不带 v2／SIGN，专门证「回退姿势」这棵树本身可编可测）；跑完有「归档用例非空」守卫（grep `updater_back`／`keyring_back`，`:74-82`）——归档因意外没注册而空跑必须判红；纪律与 fuzz 一致：独立 workflow、不拦主流水线、无任何 publish/deploy 步骤。
- **soak-nightly.yml**（#12 长跑车道，非本档改动）：cron `37 18 * * *` + dispatch（`duration_s` 默认 7200 等）；判定真源 `examples/soak_probe/verdict.cpp`、趋势归档真源 `scripts/soak_history.py`；只归档 Actions 工件、不回写 main。
- **gitee-notes-sync.yml**（发布链运维件，非本档改动）：**仅 `workflow_dispatch`**（input `tag` 必填）⇒ push/PR/定时主流水线零影响；只把 GitHub Release 正文单向同步到 Gitee 同名发行版（只改 body/name，`tag_name` 同值回传），不建发行版、不动附件／`target_commitish`／prerelease 位。

## 6. 发布操作注意（判例沉淀）

- CI 里未门控的 publish＝普通 push 替你发版——查远端 tags 而不是查我方命令；门只在被推的那棵树里生效（先加门再推）。
- 取消在跑的发布：publish 开跑前用 api POST cancel run，并三项验证（run cancelled / publish cancelled / 0 tag 指向该 sha）；cancel 收敛是异步的，勿过早判完成。
- tag 钉被验证 commit；发布/tagging 需明示授权；镜像（Gitee）齐平需要在下载时刻二次确认（清单在生成时定死；v2 下被镜像的对象＝单份 `manifest-feed.json`）。
