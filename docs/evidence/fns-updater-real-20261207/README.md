# 线 D 真机取证账 · updater v2（dated 2026-12-07）

三块账**分开落**，互不代称：① Windows keyless 执行链（两台 Windows 独立复现）／② Debian13 的 v2 面／
③ 三平台安装策略。每块都写「测了什么／没测什么／哪台哪个 sha」。制品指纹见 `sha-anchors.txt`，
逐件校验和见 `MANIFEST`（`shasum -a 256 -c MANIFEST` 在本目录内可直接跑）。

> **dated 2026-12-07 收口指针**：本目录＝**修前树** `5f2a3e2` 的原证（取证轮只记账、未动源）。落账之后，
> D1／D2／D3／D5 与那条「未签 Windows 包 × 默认 Simple 档」的后果已在主干各有一笔（`25e80a2`／`20a1c0b`／
> `4572a86`／`1ca1bbc`／`2210273`，见重建方案 §25.1）。⇒ 本目录的 Windows 红是**那些修复笔的来处**，
> 不是当前 `main` 的现况；修后 Windows 面**未在本轮重跑**，勿据本 README 与那些笔并列称「修后已验」。

---

## 0. 采集基线（三块账共用）

| 项 | 现测值 |
| --- | --- |
| 被测源 | `5f2a3e2ee03e172005b1cd43839af763a2ad585a`（任务下达时的 `main`） |
| 源快照 | `/tmp/fns-lineD-src.tar.gz`，sha256 `e0ec3aba5a8a0db0e0b18c87d445438ac5bc1a3675d6e07fbc0c81c9e495b068`，6,188,287 B，1308 个跟踪文件（`COPYFILE_DISABLE=1` 打，避 mac bsdtar 的 AppleDouble 坑） |
| 快照落机复核 | Win200 `certutil` ＝ `e0ec3aba…`；H255 `certutil` ＝ `e0ec3aba…`；Debian13 同 tar 解包。**三台同源是实证，不是假设** |
| 落账时的本机 HEAD | `e48649e029672eda59e549d4852d455f5847d056`（写档前 `git rev-parse HEAD` 现测；本档写作期间 HEAD 从 `5f2a3e2` 连进 7 笔，故以实测值为准） |
| `5f2a3e2..HEAD` 之间的笔 | `10a166f`／`cad7af4`／`aaa1f12`／`ce63e02`／`36ca75f`／`f13c3d8`／`e48649e` 共 **7 笔** |
| 其中动到本轮被测面的 | `aaa1f12`（线 A 注入源凭据门：`updater/src/feed.cpp` ＋ `include/fns/updater/feed.h`）与 `ce63e02`（WP-12 异步取包面：新增 `updater/{async.h,async.cpp,async_download_test.cpp}` ＋ `CMakeLists.txt` +9 行） |

**因此本账的边界**：三台的绿与红都只钉 `5f2a3e2`。线 A 的凭据门与 WP-12 的 `async_download` 用例
**不在本轮任何一格内**（快照里既无该码亦无该用例），不得据本账称它们在 Windows／Debian 上已过。
另：`git diff --name-only 5f2a3e2..HEAD -- updater/ scripts/ CMakeLists.txt` 现测＝7 个文件
（`CMakeLists.txt` ＋ `updater/{async.h,feed.h,async.cpp,feed.cpp,async_download_test.cpp,feed_test.cpp}`），
`updater/tests/manifest_test.cpp` 与 `release_chain_v2_probe.cpp` 均在其中**未被改动**，故 D2／D3 两条
缺陷在 HEAD 上同样成立（引用前仍需按 §「复核配方」重测）。

**硬禁区执行账（逐条自证）**：
- 零 push／零 tag／零 dispatch／零仓库变量写入：全程未执行任何 `git push`、`gh release`、`gh workflow run`、
  `gh variable set`；远端仓库状态未被本轮触碰。
- 发布链只走只读侧与桩：① 的 tier 夹具全部带 `--dry-run`（`win200-tier_keyless-cap.txt` 首行即
  `fns: release dry-run (只读，零写操作)`）；执行链用例的 `gh`／`git` 是 harness 自造的桩，
  桩的 journal 文件在两条 keyless 用例后**根本不存在**（`win200-keyless-journal-exists.txt` ＝ `NO`，
  `win200-keyres-journal-exists.txt` ＝ `NO`）。
- 真机写入面：只在各机新建隔离目录（`D:\fns-lineD-20261207`、`C:\fns-lineD-20261207`、
  `/home/lin/fns-lineD-20261207`、`/tmp/fns-lineD-mac`）；各机主树（Win `D:\Projects\fenestra`、
  Deb `/home/lin/fenestra`）与历史证据目录**一字未动、一删未删**。
- 仓内唯一写入面＝本目录 ＋ `docs/updater-v2-rebuild-plan.md` 末尾追加段（只追加，§22 原账未删一行）。

**复核配方**（要重跑就用这个，别猜）：
```
tar -xzf <快照> -C <隔离目录>            # 三台同一 tar
cmake -S <隔离目录> -B build -G "Visual Studio 17 2022" -A x64 \
  -DCMAKE_BUILD_TYPE=Release -DFENESTRA_ENABLE_UPDATER=ON -DFENESTRA_ENABLE_SIGN=ON \
  -DFENESTRA_BUILD_TESTS=ON -DFENESTRA_ENABLE_UPDATER_BACK=ON \
  -DCMAKE_CXX_FLAGS="/EHsc /DpgKnownCertificate=pgKnownSubject /wd4127 /utf-8"   # 仅 Windows 需这段规避，见 D1
cd build && ctest -C Release              # Windows 必须先 cd 进 build 目录
```
Debian 侧另需 `-DCMAKE_CXX_FLAGS=-Wno-unused-function`（见 D5）＋ xvfb。

---

## ① Windows keyless 执行链（发布侧第二阶②的远端等价，只到交互门前）

### 测了什么（Win200 为主，H255 独立复现）

**机器与编译器**（`win200-cfg-tier.log` 首三行现测）：Win200 `192.168.2.200`，MSVC 19.44.35230.0
（VS2022 Community，MSVC 14.44.35207），Windows SDK 10.0.26100.0，宿主 OS 10.0.26300。
H255 `192.168.2.125`：同一编译器 19.44.35230，SDK 只有 10.0.22621.0，OS 10.0.26300.9974。

**判据一＝keyless 全链跑到交互门前**（`win200-keyless-cap.txt`，逐行按序）：
`前置件: keyless（trust_tier=simple，无 secret_key_ref）` → 续传跳过 plan/build/package →
`sign(binary) windows authenticode: skipped(no-credential)` → `[manifest] 完成` →
`sign(manifest): 跳过（trust_tier=simple 且未配 secret_key_ref…）` →
`verify: manifest-feed.payload.json 裸清单核过三件（version 一致＋地址全 https＋payload 非空），seq=3` →
`交互门: 即将写远端` → `停在 upload-assets` →
`交互门: 非交互终端且未传 --yes＝停（P6 默认安全侧）`。
对应码锚（本轮未改码，逐条现读）：`tools/cli/src/release_config.h:29`（`keyless()`）、
`release_config.cpp:319-350`（tier 校验＋keyless 时跳过 64-hex／引用探测）、
`release_pipeline.cpp:95-115`（`signer.empty() && !keyless` 才失败）、
`release_trust.cpp:60-93`（`verify_keyless` 三件）、`:132-139`（sign 跳过）、`:169`（verify 路由）。

**判据二＝远端零写**：两条 keyless 用例的桩 journal **从未创建**（`NO`／`NO`）＝比「journal-lines 0 命中」
更强的形态；`--dry-run` 夹具另有首行只读声明。

**判据三＝残留信封反证**（`win200-keyres-cap.txt`）：手工往 `.fns-release/9.9.9/manifests/` 塞一个
`manifest-feed.json` 信封后，链停在 `verify` 并报
`verify: keyless 通道却有 manifest-*.json 信封残留＝状态表与产物不一致…停手`，
且**没有**出现 `裸清单核过三件`、**没有**到达 `交互门`／`确认上传并发布`。journal 同样 `NO`。

**tier 五态夹具逐条 dump**（Win200，实跑 CLI 输出，非推断）：

| 夹具 | 期望锚 | 实机回显（节选） |
| --- | --- | --- |
| `tier_keyless`（`:390`） | 走 keyless | `trust_tier: simple ＝ keyless：sign(manifest) 跳过、verify 改核裸清单` |
| `tier_default`（`:394`） | 要公钥 | `public_key 须为 64-hex…确要零凭据发布＝release.trust_tier = "simple"` |
| `tier_bogus`（`:399`） | 拒非法 tier | `release.trust_tier 取值非法 "Simple"（合法：high \| simple…）` |
| `tier_half`（`:404`） | 拒半填公钥 | `public_key 已填则须为 64-hex（keyless 通道可整体留空）` |
| `tier_keyed`（`:409`） | 拒非白名单引用 | `secret_key_ref 前缀不在白名单（§5.1…）` |

**整册回归**：
- Win200 `build-upd`（三门全开）：ctest `#83 cli_release Passed 2.58s` ＋ `#84 cli_release_exec Passed 30.19s`
  ＝100%（`win200-win-ctest-cli.log`），真 `fns-sign.exe` 指纹 `2a0c596e…` 在册；
  exec 册自身收尾 `test_cli_release_exec: all cases passed`（`win200-win-exec-full.log`）。
- 隔离复跑（只留 setup＋keyless 两章，harness 副本 `win200-kls-harness.cmake`）：
  `all cases passed`（`win200-kls-run.log`）＋上面两份 journal 存在性件即出自这一跑。
- **H255 独立复现**：`#72 cli_release Passed 2.93s` ＋ `#73 cli_release_exec Passed 29.35s`
  ＝100%（`h255-win-ctest-cli.log`）。①的判据集因此在两台 Windows、两个 SDK 上都成立。

### 没测什么／红在哪（Windows 侧缺陷账，四条，全有日志）

- **D1（编译面缺陷，两台复现）**：`updater/src/pkg_sign.cpp:57` 写 `file.pgKnownCertificate`，
  而新版 wintrust.h 该成员已名 `pgKnownSubject` ⇒ 未加旗标即 C2039。
  Win200＝SDK 26100 报在 `wintrust.h(220,16)`（`win200-build-win.log`）；
  H255＝SDK 22621 报在同源文件 `wintrust.h(217,16)`（`h255-build-undef.log`）。
  **本轮未改源**，只以 `/DpgKnownCertificate=pgKnownSubject` 规避（覆写 `CMAKE_CXX_FLAGS` 会丢默认
  `/EHsc`，故同串补回；`/wd4127` 是给 `updater/tests/cancel_event_test.cpp:127` 的常量条件）。
  ⇒ 这条是**可立的码笔**：Windows 上「未改源的 v2 构建」目前是断的。
- **D2（测试件在 MSVC 不编）**：`updater/tests/manifest_test.cpp:101` 与 `:114` 的
  `R"({"a":"\uD83D\uDE00"})"` 触发 C3850（通用字符名非法），Win200（`win200-build-manifest.log`）与
  H255（`h255-build-manifest.log`）逐字同错；H255 那台已带 `/utf-8` ⇒ **`/utf-8` 不是解**（已实测否证）。
  后果：`manifest_test.exe` 无产物，Win200 的 v2 单元为 **23/24**（`#22 manifest ***Not Run`，
  `win200-win-v2-units.log`）。同文件在 AppleClang 与 GCC 均 Passed（见 ②／③ 的 mac 格）。
- **D3（契约用例在 Windows 真红，根因已实测钉死）**：`release_chain_v2` 在 Win200 与 H255 同点失败＝
  `release_chain_v2_probe.cpp:141 taken.has_value()`（`win200-win-ctest-chain.log`）。
  为把「可能是包体证据门」从推断升格为实测，我在**隔离副本**的 probe 里插了一行 DIAG（仓内原文未动）：
  `h255-chain-diag.log` 实测回显 `DIAG download_update err=package untrusted | asset=…\Fenestra-1.4.2-windows-x64-unsigned.exe | trust=0`。
  机制链现读齐：`config.h:62` 默认 `SecurityLevel::Simple` → `updater.cpp:22-24` Simple ⇒
  `trust = RequirePlatformSignature` → `download.cpp:154` 落地前 `verify_package_trust` →
  Windows 的 `code_bearing()`（`pkg_sign.cpp:43-46`）对 `.exe` 为真 ⇒ 真跑 `WinVerifyTrust` →
  39 字节桩包判不信任 → `PackageUntrusted`（`pkg_sign.h:46-48` 只放 `Trusted`/`Unsupported`）。
  Linux（`pkg_sign.cpp:150-153` 恒 false）与 mac（`:85-87` 只认 `.app`，夹具是 `.dmg`/`.zip`）都落到
  `Unsupported` 放行，故同码 mac／Debian Passed。
  ⇒ **判定：这不是产品功能红，是契约用例的夹具形态与档位不自洽**（仓内 `pkg_sign_test.cpp:270`
  已把「strict client 取未签 `.exe` ⇒ `PackageUntrusted`」当正向断言钉住，行为是设计意图）。
  修法属后续码笔（四选一：harness 把取包腿设 `High`／夹具改用非代码形态扩展名／桩包真自签／
  或让契约用例显式跳过包体证据段），本轮**未动源**，只交付诊断。
  **连带口径问题（待裁，非本轮可结）**：Windows 发布物目前是 `-unsigned`（本轮 keyless 链里也实测到
  `sign(binary) windows authenticode: skipped(no-credential)`），而客户端默认 Simple 档在 Windows 上
  对 `.exe` 要求包体签名 ⇒ 一旦下游接上默认档，**自家未签 Windows 包会被自家更新器拒**。
  本轮 `git grep` 现测：仓内除 `release_config.h:23` 注释外无任何调用点设 `security_level`，
  即下游尚未接入 ⇒ 影响面暂只在未来狗粮。此事需要一次明确裁定（签 Windows 包／或 Simple 档在 Windows
  的降级口径写进文档），本轮只记账不改口。
- **D4（GUI 端到端未收）**：`e2e_update_back` 在 Win200 ＝ `***Skipped`（`e2e_guard` 返 77，
  SSH 是 services 会话无桌面；`win200-win-ctest-e2e.log`）。本轮未按手法真源用 schtasks 投控制台会话补跑
  ⇒ Windows 真机 GUI 安装链**未验**，见 ③ 的待真人格。

---

## ② Debian13 的 v2 面

### 测了什么

**机器**：`lin@192.168.50.130`，GCC 14.2.0（Debian 14.2.0-19），全新 binaryDir
`/home/lin/fns-lineD-20261207/build-v2`。configure 现测回显（`deb13-cfg-v2.log`）：
`HTTP transport: libcurl`／`zstd asset compression enabled`／`X11 backend: libsecret keychain enabled`／
`X11 backend: WebKitGTK enabled (webkit2/webkit2.h)`；WebKitGTK 版本机上 `pkg-config` 现测 **2.54.3**。

**三门自述选档**＝全 ON：`FENESTRA_ENABLE_UPDATER=ON`（v2 模块与其 24 项单元，门在
`CMakeLists.txt:380`，用例注册 `feed:502`／`security_level:553`／`pkg_sign:559`／`cancel_event:565`／
`electron_feed:572`／`electron_chain:578`）＋`FENESTRA_ENABLE_SIGN=ON`（`fns-sign` 独立门 `:586-597`，
`release_chain_v2` 契约靠它在 `:607` 注册）＋`FENESTRA_ENABLE_UPDATER_BACK=ON`（备用档门 `:252`／`:1638`，
`update_back` e2e 在 `:1731-1732` 注册）。理由＝一册同时压住「v2 单元／发布链契约／BACK 的 Linux e2e」，
不必开三棵树；代价是五态势计数不能在本格横比（计数口径见 §24.1）。
注意：此快照里 `async_download` **尚未存在**，故 v2 单元是 24 项，不是 HEAD 上的 25 项。

**结果**（逐件 Passed）：
- v2 单元 **24/24**：`deb13-v2-units.log` 里 error/version/channel/updater_options/http_iface/manifest/
  keyring/release_state/trust/download/download_verify/feed/pe_probe/nsis_verify/apply/events/install/
  service/service_policy/security_level/pkg_sign/cancel_event/electron_feed/electron_chain 全 Passed，
  `100% tests passed, 0 tests failed out of 24`。
- 发布链↔客户端契约 **`#40 release_chain_v2 Passed 0.34s`**（`deb13-v2-chain.log`；探针二进制
  `9a5f4f48…`）。＝同一条契约在 Windows 红（D3）／在 Linux 绿，平台差已被两侧日志对齐钉住。
- **`#122 e2e_update_back Passed 1.24s`**（`deb13-v2-e2e-back.log`，`xvfb-run -a` 下跑；
  二进制 `update_smoke` `45c8043f…`；Label 面 `e2e`/`gui` 各 1.24 sec\*proc＝用例真进了 e2e 档）。
- 安装策略 6 项（install/service_policy/options/apply/events/cancel_event）在机上直跑 **ALL PASS／RC=0**
  （`deb13-install-policies.log`；`service_policy_test` `c2e8e246…`）。

### 没测什么／红在哪

- **D5（Linux 编译面缺陷）**：`pkg_sign.cpp:31` 的 `extension_of()` 在 Linux 的 `#else` 分支（`:150`）
  无人使用 ⇒ `fns_apply_warnings` 的 `-Werror` 下报 unused-function。本轮以
  `-DCMAKE_CXX_FLAGS=-Wno-unused-function` 规避（未改源）。mac／Windows 两支都用到它，故只在 Linux 显形。
- **Xvfb 不给像素证据**（手法真源既有判例：Xvfb 截图恒白）⇒ 本轮 Debian 只交 ctest 断言面，
  **未做**注入桩／`elementFromPoint`／自击回执那套观感取证；真桌面（非 Xvfb）下的自启项、触发安装、
  真合成器透明观感＝待真人（见 ③）。
- 未跑：ASan/UBSan 面、bench/尺寸门、全量 e2e 册（只点跑 `e2e_update_back` 一条）、BACK 模块的其余 e2e、
  Debian 上的 `fns release --dry-run` 真实工程（①的 CLI 账在 Windows，Linux 侧本轮未派）。

---

## ③ 三平台安装策略（各一格的实机账）

**口径锚（现读）**：`config.h:16-18` 注明只有 `DeferredAtStartup` 三平台可兑现（`:24-27` 三档语义，
`:57` 默认 `DeferredAtStartup`）；入口 `service.h:86`（`quit_and_install`）／`:90`
（`install_pending_at_startup`）；补装硬序在 `install.h:52`（读标记 → 复算摘要 → pre_apply/apply →
**仅成功时**清标记）。

**每平台一格，代码路径全在真机跑过（制品见 `sha-anchors.txt`）**：

| 平台 | 二进制 | 结果 | 证据 |
| --- | --- | --- | --- |
| Windows（Win200） | `service_policy_test.exe` `ab931440…` | ALL PASS（含 install/options/apply/events/cancel_event 共 6 项） | `win200-install-policies.log` |
| Linux（Debian13） | `service_policy_test` `c2e8e246…` | ALL PASS（同上 6 项） | `deb13-install-policies.log` |
| macOS（本机＝192.168.2.219 口径那台） | `service_policy_test` `95d80349…` | 7/7 Passed（策略 6＋契约 `release_chain_v2`） | `mac-policies.log` |

**这三格实际断言了什么**（`service_policy_test.cpp`，逐段现读）：
- 默认档 `DeferredAtStartup`（`:36-66`）：`quit_and_install` 返回包路径但 `apply_calls == 0`、
  事件流**零条**（反向锚：默认档当场装＝把不可逆动作放回退出路径），且待装标记落盘带
  `package`/`version`/非空 `sha512_b64`。
- `ImmediateOnQuit`（`:68-92`）：`apply_calls == 1`、事件 `[applying, applied]`、
  且**不留**下次启动的重复标记。
- `RelaunchNow`（`:95-125`）：未交重启目标 ⇒ `ApplyUnsupported` 且 `apply_calls == 0`
  （反向锚：先装后拒会把宿主已退出路径上的动作做掉）；交付目标（即便映像不存在）⇒ 装完
  `[applying, applied]`，relaunch 失败另计。
- 无策略／策略判失败／补装缺策略三处（`:127-168`）：均不得静默成功，且**拒绝时标记留在原地**。
- 另有 macOS 侧全量补强（本轮顺带，同一快照 5f2a3e2、同一 tar、无任何规避旗标即编过）：
  v2 单元 **24/24 含 `manifest`** ＋ 契约 `release_chain_v2` ＝ **25/25 Passed**（`mac-v2-units.log`）
  ——即 D2／D3 两条都是 Windows 专属，非跨平台通病。

### 待真人（逐格列明，**不得**用 CI 或本机代称）

1. Windows：重启后 `DeferredAtStartup` 是否真的补装起来并首次启动新版本（需 schtasks 投控制台会话＋肉眼）；
   GUI 会话内 NSIS 安装器的 UAC 同意框（手法真源既有判例：`PromptOnSecureDesktop=1` ⇒ 远程会话内任何进程
   都点不到，必须真人）。
2. Debian13：真桌面（非 Xvfb）下的开机自启项与补装后首次启动；真合成器下的透明窗观感。
3. macOS：重启后登录项补装是否起来；`RelaunchNow` 的真重启观感；下载包在 Gatekeeper／公证下的实际弹窗。
4. 三台共同：「装完是否真起了新版本」＝需肉眼或版本回读。本轮只到 marker 写入与 apply 调用面，
   没有把「新版本进程存在」这一格算成绿。

---

## 判例（本轮新学，值得抄进手法）

- **红先分「制品缺失」与「产品」**：mac 首跑 `release_chain_v2` 报 `::error::找不到签名工具 …/fns-sign`，
  是我的 `--target` 清单漏了 `fns-sign`（契约用例在 `CMakeLists.txt:607` 要求该目标产物），补编后 Passed。
  契约类用例见这类文案先查目标产物在不在，别记成平台缺陷。
- **同一红在第二台机上复现才算平台结论**：D1／D2／D3 全部在 H255 独立复现（不同 SDK：22621 vs 26100），
  这才允许写「Windows 面」；只 Win200 一台时只能写「Win200 实测」。
- **D3 的升格手法**：契约断言只回 `taken.has_value()`，不给错误码；在隔离副本插一行 DIAG 再跑，
  把「疑是包体证据门」变成 `err=package untrusted` 的实测串（插桩件在 `sha-anchors.txt` 里已标
  「非仓内原文编译产物」，仓内文件零改动）。
- **二进制指纹不可跨机横比**：H255 的 `fns.exe`（`b8236def…`）与 Win200 的（`ba86a2ec…`）不同值，
  而源 tar 两侧复算同为 `e0ec3aba…`＝差异出自 SDK 与链接期输入。报指纹必须带机名＋SDK。
- **本地 `echo` 写日志会吃掉路径里的反斜杠转义**：`"D:\fns-lineD…\build-upd"` 落盘成
  `D:ns-lineD…uild-upd`（`\f`＝换页、`\b`＝退格）。本轮踩在 `win200-win-ctest-e2e.log` 与
  `h255-win-ctest-cli.log` 头部，已用 python 按字节修回并留此记录；跨机路径串一律走文件或正斜杠。
- **修完一类坑的同一轮，自己追加的台账又踩了它（连环踩）**：api.md 的站内 404 链接修掉后，本 README
  追记 2 又写了 `[…](../../updater/tests/cancel_event_test.cpp)`，`docs/evidence/` 两级深 ⇒ `../../`
  恰好逃出 mkdocs docs 面，strict 当场中止（run `47833310489`）。收尾判据＝`mkdocs build --strict`
  RC=0 且输出里 `not found` 计 0（硬门），链接形 grep 只当辅助——**判例正文引用模式本身会被
  grep 自命中**（本条引文就是命中的那 1 处），要 0 命中的可重复判据得把命令写进脚本或 CI，
  正文只留结论。
- **run `pending` 时 jobs 列表为空 ⇒ `pend=0` 是假落定**：哨把未注册作业读成「全部完成」，
  Release 面被误判 settled。收尾三件套＝run 级 `completed` **且** jobs 已注册（`length>0`）**且**
  未完作业数 0；只认其一都会漏。

## 残项／清理清单（本轮**未删**，等逐项裁；历史目录不动）

- Win200：`D:\fns-lineD-20261207\`（`build-keyless`／`build-tier`／`build-upd`／`out-tier`／`out-kls-ev` 散件＋`*.log`）。
- H255：`C:\fns-lineD-20261207\`（`build-plain`／`build-plain` 内插桩后的 probe 源件）＋`C:\Users\lin\fns-lineD-src.tar.gz`＋`C:\Users\lin\fns-lineD-diag-probe.cpp`。
  ⚠ 该机 probe 源文件仍是**插桩副本**，若下轮复用此树须先还原（仓内 `updater/tests/release_chain_v2_probe.cpp` 未被触碰）。
- Debian13：`/home/lin/fns-lineD-20261207/`（含 `build-v2`）。
- 本机：`/tmp/fns-lineD-mac/`（src 内 probe 为插桩副本）、`/tmp/fns-lineD-src.tar.gz`、
  `/tmp/test_cli_release_exec_kls2.cmake`、`/tmp/fns-lineD-manifest-probe.txt`。
- 未动：Win `D:\Projects\fenestra`、Deb `/home/lin/fenestra`、各机历史证据目录。

## 追记 2（dated 2026-12-07 · CI 面收账：修后主干全绿＋压警告旗标的负债显形）

- `01bb273`（docs 修笔）三面＝CI **6/7**（唯一红 `windows`＝Package build）／Release **4/5**（唯一红 `windows`＝Build）＋
  `publish completed/skipped`／docs `deploy success`。原件 `ci-perjob-01bb273.txt`。
- 两格红同因＝`updater/tests/cancel_event_test.cpp:127` 的
  常量条件 `CHECK` 触发 MSVC `C4127`→`C2220`（/WX），日志原行 `win-ci-01bb273-windows-build-c4127.log`
  （C2220／C4127 全量各恰 1 命中＝唯一违例点）。这正是本目录早前 Windows 取证构建用 `/wd4127` 规避所
  **掩盖的负债**：旗标一撤、CI 首次真编 v2 的 Windows 面，就连本带利显形。
- 修法笔 `0934bcd`＝别名锚改 `static_assert`（编译期事实，语义更强），不用压警告旗标；mac 隔离复编复跑锚
  `mac-c4127-fix-isolated-build.log`（CFG/BUILD_RC=0＋`cancel_event_test: ALL PASS`；C4127 系 MSVC 专属，
  本机不复现＝边界如实）。
- 修后面 `0934bcd`＝**CI 7/7 全绿**（windows step9：`release_chain_v2 #42 Passed 0.56s`／
  `cli_release_exec #85 Passed 35.39s`／`100% tests passed, 0 tests failed out of 131`，原件
  `win-ci-0934bcd-windows-green.log`；step6 Build 的 C2220/C4127＝0）＋**Release 4/4**＋`publish skipped`＋
  0 tag（`ci-perjob-0934bcd.txt`）。docs 面该笔未触发＝paths 过滤正例。
- 待真人格子（③ 的五项＋Windows 真机 GUI 端到端）**不变**；CI 的 131 例绿不代称真机。
