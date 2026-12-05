# fenestra #24 签名凭据判定表证据（macOS，2026-12-05 深夜）

对应修＝`5152ae9 fix(cli): #24 sign(binary) 黄列覆盖 ATS 凭据形态`（同轮顶红根修＝`aa49a6f`）。
落地说明见 issue #24 评论 `7439897187`。本目录只放原件，结论不在此重复。

| 项 | 值 |
| --- | --- |
| 被测源码 | fenestra `5152ae9e3012b71592de7cbe1892ecfd8bacc567`（`tools/cli/src/cli_common.cpp` blob `90619c3e041487153833c897afa4f952a6c83c57`） |
| 探针 | `mac-ats-truth-probe.cpp`：只声明并调用 `fns::cli::windows_sign_credential_present()`，**不复刻判定逻辑** |
| 编译命令 | `c++ -std=c++23 -Wall -Wextra -I tools/cli/src /tmp/ats_truth_probe.cpp tools/cli/src/cli_common.cpp -o /tmp/ats_truth_probe`（真链接被测 TU，非桩） |
| 本机 | macOS 15.8.3 / arm64，Apple clang；工作树 `/Users/lin/Projects/fenestra` |
| 判定表基准 | `scripts/sign_windows.ps1:34-36` 的参数默认值口径＝ATS 三件套全非空即就绪，否则看 `FNS_SIGN_PFX_BASE64` |

## 绿账：修复后 7 案 ALL-MATCH（`mac-ats-truth-probe-green.log`，exit 0）

| # | PFX | ATS endpoint/account/profile | 期望 | 实测 |
| --- | --- | --- | --- | --- |
| 1 | 未设 | 未设 | 无凭据 | 一致 |
| 2 | 非空 | 未设 | 有凭据 | 一致 |
| 3 | 未设 | 三件齐 | 有凭据 | 一致 ← **#24 报的漂移案** |
| 4 | 未设 | 缺 profile | 无凭据 | 一致 |
| 5 | 未设 | 缺 account+profile | 无凭据 | 一致 |
| 6 | 空串 | 三件齐 | 有凭据 | 一致 |
| 7 | 未设 | 三件全空串 | 无凭据 | 一致 |

## 反向锚：变异体必红（`mac-ats-truth-probe-mutant-red.log`，exit 1）

把 `windows_sign_credential_present()` 的返回式临时退回修复前形态（`return !get_env("FNS_SIGN_PFX_BASE64").empty();`），
重编译同一探针 ⇒ **恰好第 3、6 两案 MISMATCH**（两个 ATS-only 组合都判成「无凭据」），其余 5 案仍 ok，末行 `PROBE-RED`。
即该判定表确实咬住本次修复引入的行为差，不是恒绿表。还原后 `touch` 源重建 → 再绿（绿账即还原态复跑所得）。

## 同轮回归（非本目录原件，仅记判据）

- `ctest -R cli_`（Debug 树 `build-wp45`）：7/7 Passed，含 `cli_release_exec`。
- `python3 scripts/check_line_limit.py`：在 `8b5b359` 的干净检出上 `OK: all first-party sources <= 500 lines`。
- 豁免边界反向锚：`docs/evidence/**` 豁免，`src/kernel/asset.cpp` 与 `tools/cli/src/release_stages.cpp` 仍受检，
  `build*`／`third_party/` 行为不变。

## 未覆盖（勿当已验）

- **端到端黄列文案未跑**：该分支 windows-only（`platform_token()` 为编译期令牌），且 CI windows runner 上
  `pwsh` 在 PATH、`test_cli_release_exec.cmake` 只把桩目录前置进 PATH 而非替换 ⇒ 两半条件都无法在自动化面成立。
  故意不往夹具里塞取不到值的断言。补验二选一：Win200 剔 `pwsh` 出 PATH 手跑 `fns release` 留 stdout 档，
  或以本判定表＋变异锚作关闭依据。
- Windows 真机面未跑本轮探针（探针本身跨平台可编译，但 ATS/PFX 组合的真机侧语义已由
  `sign_windows.ps1` 四案实跑覆盖，见 `docs/catchup-release-chain.md` §11）。

## 原件 sha256（本轮快照，3 件）

```text
9be542c2aac8c54d…  mac-ats-truth-probe.cpp
f24fa7aa27718e00…  mac-ats-truth-probe-green.log
a7969426b4666d75…  mac-ats-truth-probe-mutant-red.log
```
