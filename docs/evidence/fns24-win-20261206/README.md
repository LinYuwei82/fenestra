# fenestra #24 Windows 端到端黄列 A/B 取证（windows-2022 runner，2026-12-06 凌晨）

补的是 `docs/evidence/fns24-20261205/README.md`「未覆盖」段欠的账：**缺 `pwsh` ＋ ATS 凭据在位必须出声**这条端到端文案，
本轮在 CI 的 windows 执行面上取了 A/B 两本原件（基线绿／变异红），不再只靠判定表＋变异锚推断。

| 项 | 值 |
| --- | --- |
| 被测用例 | `scripts/test_cli_release_exec.cmake` case 9（9a 正向＝ATS 齐／9b＝仅 PFX／9c 负例＝两套都不在位；blob `efe772d0c6d7d069dd0a6d1bde0f56e9d9c6b343`，**两本账同一 blob**） |
| 注册面 | `if(TARGET fns-sign)` ⇒ windows 只有 ci.yml 该 job 第 9 步 `Package build (updater, signing tools)` 的 `build-pack`（`-DFENESTRA_ENABLE_UPDATER=ON`）注册本案：`build`＝88 例（无本案）、`build-pack`＝101 例（本案＝`#57`）。unix/macOS 面 `build` 默认带 `fns-sign`＝95/96 例含本案 |
| A 基线（绿） | run `47539354530`（push `c85cfe4dbcaacc6ddae94a5786f9dbb908b70117`＝变异分支的父）· job `windows` id `145733905774` · `57/101 cli_release_exec Passed 32.72 sec` · `100% tests passed, 0 tests failed out of 101` · 原件 `cli-release-exec-windows-main-c85cfe4-passed.log` |
| B 变异（红） | run `47539518265`（pull_request `ea79358`，PR #26，分支 `probe/fns24-mutant`）· job `windows` id `145734389935` · `57/101 cli_release_exec ***Failed 24.81 sec` · 红点 `CMake Error at .../scripts/test_cli_release_exec.cmake:701 (message)`＝「ATS 凭据＋缺 pwsh 未出黄列＝配了凭据没生效还不知道（#24 旧形）」· `57 - cli_release_exec (Failed)` · `99% tests passed, 1 tests failed out of 101` · 原件 `cli-release-exec-windows-mutant-ea79358-failed.log` |
| 变异体唯一差 | `tools/cli/src/cli_common.cpp` blob `90619c3e…`（修复态）→ `a39bb0da…`（`windows_sign_credential_present()` 返回式退回只认 `FNS_SIGN_PFX_BASE64`）；用例脚本 blob 不变 ⇒ 两本账构成同剧本 A/B |
| 判据真源 | `scripts/sign_windows.ps1:143-152`（ATS 三件套全非空即就绪，否则看 PFX）；产品侧调用点 `tools/cli/src/release_stages.cpp:306-311` |

## 反向锚（两本原件均 0 命中，故绿/红都不是假象）

```bash
grep -c -E "PATH 收缩后仍解析到 pwsh|无凭据也出黄列|缺 pwsh 却走了 authenticode 分支" <两份原件>   # 均 0
```

- `PATH 收缩后仍解析到 pwsh`（第 686 行的用例前提自检）0 命中 ⇒ runner 上 `pwsh` 确被剔出 PATH，黄列分支真可达；若未剔干净，本案会直接红而不是静默恒绿。
- `无凭据也出黄列`／`缺 pwsh 却走了 authenticode 分支` 0 命中 ⇒ 9c 负例与「没绕去跑 pwsh」锚未触发。
- 变异账的 `***Failed 24.81 sec` 段同时打印 `[sign(binary)] 完成` 后停在 `manifest`（runner 无 python）＝红因是断言而非链崩；用例本身按 `EXPECT_ANY` 不看退出码。

## 同轮 mac 面（非本目录原件，仅记判据）

- 本机 `cmake -P scripts/test_cli_release.cmake`＝11 案（含 #24 同源新增 case 11a–11e）、`scripts/test_cli_release_exec.cmake`＝9 案全 Passed。
- 落地树＝远端顶端 `0159b8e` ＋ 重放单笔 `f702c22`（`git diff` 对 `2d0024f` 的 5 路径逐字节相同）；在该树全新 configure/build 出的 `fns` 上实拍三档读数，部分在位＝
  `fns: mac 公证: env 凭据不完整（缺 FNS_NOTARY_TEAM_ID）＝脚本不走 env 路，§5.3 黄列降级，非停`。
- mac 公证用例的变异回归：`macos_notary_missing_env()` 退回只查 `APPLE_ID`+`PASSWORD` ⇒ 桩第 232 行锚命中而红；还原后 `cli_common.cpp` sha256 逐字节同原（`cd93dc5ed828626164aba6bdb1cc8c6c3576d5e20a43e8244e56a3e9692e75f0`）。

## perf (windows-2022) 红分诊（同 run，非 #24 射程）

原件 `perf-windows-mutant-ea79358-bench-blocked.log`：`Benchmark and size budget` 步判 `asset_ns +135.3%`／`asset_over_ctrl +184.8%` ⇒ `bench_history: BLOCKED——asset/ctrl 比值超历史中值容忍（真回归形态，非池级慢窗）`。
历史中值来自 `bench-history` 分支且 PR 事件同样取到（非基线缺失）；变异只改 CLI 判定函数与桩脚本，不触 asset 路径，同族基线 run 该 job 绿 ⇒ 记为 perf 面待观察，不作为 #24 判据，也不据此改产品码。

## 未覆盖（勿当已验）

- `f702c22` 自身 push 的 CI/Release per-job 账本轮取证时刚起，收账钉该 sha，勿凭父笔 `c85cfe4` 的全绿代称。
- Windows 真机（Win200/H255）未跑本轮 PATH 收缩案——CI windows runner 已覆盖该分支；真机面留给发布轮 §11 台账。
- `release --dry-run` 的 Windows 整列输出仍缺（判为功能新增，另议，不并入 #24）。

## 原件 sha256（3 件）

```
2d05569391fc8b4bcba53196193bf3bca337ae52889e22551f198ed23b9a66da  cli-release-exec-windows-main-c85cfe4-passed.log
fb09cc6e67587ed42edb8ccdbbc6731448f471cadb84ea7dca2365232dc1fbf4  cli-release-exec-windows-mutant-ea79358-failed.log
f477be75a4066b26e535cc113d0aef4f4d52063184c231875cdd06add88e78fc  perf-windows-mutant-ea79358-bench-blocked.log
```
