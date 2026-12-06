# fns-soak-20261206：长跑探针首轮实测档（#12 长跑半边）

| 项 | 值 |
| --- | --- |
| 日期 | 2026-12-06（各件内 `started=` 字段为 UTC 原文，不换算） |
| 机器 | 本机 macOS（Apple Silicon，arm64） |
| 被测树 | 框架基线 `4c088bd` ＋ 本车道探针笔 `6e91019`（harness）／`60c3880`（归档与门）／`edce7a8`（macOS RSS 通道改 `phys_footprint`）／`3c9811b`（趋势比较集剔除 `slots`）／`464f2d9`（本证据笔）。**2026-12-06T07:4xZ 整体重放到两侧主干现顶 `d44ec0a`**（patch-id 逐笔同）＝`ab6f122`／`9a6eab6`／`2cfbba8`／`e14a670`／`718376d`；原件内的 sha 与时刻属重放前的树，不追溯改写 |
| 构建 | `cmake -S . -B build-soak -DCMAKE_BUILD_TYPE=Release -DFENESTRA_BUILD_TESTS=OFF -DFENESTRA_ENABLE_SOAK=ON`（`configure.log`）→ `cmake --build build-soak --target soak_probe`。探针源清单＝8 个 `.cpp` ＋ APPLE 侧 `appkit_host.mm`（`CMakeLists.txt` 的 soak 段）。**重放后另有一份 clean 重编原文＝`build-after-fix.log`（0 警告）**；`build-clean.log` 是首轮（`6e91019` 时代）的增量回显 |
| 口径 | 全部读数为探针 stdout 原文（`fns_soak*` 机器可读行），判定真源 `examples/soak_probe/verdict.cpp`，未经任何人工挑选 |
| 时间线 | ① 短档与首轮锚 04:16Z–04:19Z（`resident_size` 口径）→ ② ≥2h 长跑 04:57Z–07:06Z（同口径）→ ③ 补跑 ctest 注册面时发现 `#89` 间歇红（`anchor-rss-miss-before-phys-footprint.log`）→ ④ `edce7a8` 根修后重建重测 → ⑤ 07:4xZ 重放到 `d44ec0a` 并 `--clean-first` 重编，**探针侧全部原件于 07:49Z–07:53Z 整批重跑替换** → ⑥ 本链 push 后（远端顶 `4cc9f0b`），08:36Z–10:45Z 在独占空闲窗口**按修后口径重取 ≥2h 长跑**（`soak-mac-host-rerun-2h.*`，二进制与 ⑤ 同物＝`build-rerun-verify.log`）。**故本目录 `soak-mac-host-2h.*`／`gate-*-*.log` 是 ①② 的读数（跨口径，见下），其余探针类原件均为 ⑤ 的最终读数，`soak-mac-host-rerun-2h.*` 为 ⑥** |
| 纪律 | ≥2h 长跑独占机器时段、与 ctest／perf／体积读数串行；短档与锚可并行 |

## 文件

| 文件 | 内容 |
| --- | --- |
| `build-clean.log` | 探针最终构建原文（6 编译单元＋链接，无警告） |
| `configure.log` | soak 构建目录配置回显 |
| `monotonic-defect-before-fix.log` | 判例原件：单调判据修正前的 null 短档，20 个样本 `fds` 全为 45 仍被记 `fds_monotonic_run=14`（`verdict=fail`）——即「平稳曲线被误判成单调增长」这一测设缺陷的唯一实证 |
| `gate-null-20s.log` | null 后端短门：`verdict=pass`（单调判据根修后的还原轮＝「变异还原后回绿」判据件） |
| `gate-host-90s.log` | macOS 宿主后端短档（真 WKWebView＋真窗口）：`verdict=pass`、`loop_exit=0 ui_pumped=true`、对话框三支真实分支各自计数 |
| `anchor-null-rss.log` | 变异锚 rss：`reasons=rss_growth=48064>24576;rss_monotonic_run=14`、`caught=true`、`rc=0`（重放树最终二进制，`phys_footprint` 口径） |
| `anchor-rss-repeat-{1,2,3}.log` | 同一 rss 锚连跑 3 次：`rss_growth=48032／48568／48392`，全部 `caught=true`／`rc=0`＝漏抓已否证 |
| `anchor-rss-miss-before-phys-footprint.log` | 判例原件：根修前补跑 ctest 注册面，`#89 soak_anchor_rss` `Failed`、`fns_soak_anchor: mutate=rss caught=false expected=red verdict=pass`，且曲线 `rss_kb` 从 59328（round 11）塌到 17968（round 19）（md5 `bf23a2c87be12a68d4a59d08d09f35e2`） |
| `ctest-anchor-rss-3x.log` | 同锚经 ctest 注册面连跑 3 次（`Passed` 19.46／19.47／19.47 s）。**另有一组更早的三连跑 `19.60／19.47／19.47 s` 未入库**（被本组取代，逐行核对仅那三个时刻值不同），其 `/tmp` 原件随 2026-12-06 清理轮删除——需要第 4 组样本时按此说明补跑，勿据本件声称「只跑过三连」 |
| `anchor-null-slot.log` | 变异锚 slot（建窗不关）：`reasons=live_window_growth=19`、`caught=true` |
| `anchor-null-handle.log` | 变异锚 handle：macOS 无 Win32 句柄表 ⇒ 同形状改挂线程通道，`reasons=threads_growth=12>8;threads_monotonic_run=14` |
| `anchor-null-fd.log` | 变异锚 fd（`dup` 驻留）：`reasons=fds_growth=25>8` |
| `anchor-null-zombie.log` | 变异锚 zombie（子进程不回收，需 `FNS_SOAK_DEBUG_ZOMBIE`）：`reasons=children_residue=20;zombie_residue=19`（末轮转 `Z` 的时序抖动，门因是 `children_residue`） |
| `summary-null-short.md`／`summary-host-short.md` | `scripts/soak_history.py` 对两档短跑生成的归档摘要（中值／末值／峰值／NA 说明） |
| `soak-mac-host-2h.log` | **≥2h 宿主长跑曲线原件**：260/260 轮跑满，`verdict=pass decidable=true reasons=`（零红因）、`loop_exit=0 ui_pumped=true`；RSS 暖机后 77024→52304 KiB（最长严格上升段 6＜门限 8）、`fds` 260 样本全 45、`children/zombies/pending/subscribers/dialog_bad` 全程 0、`live_windows/live_webviews` 全程 1 |
| `soak-mac-host-2h.stderr.log` | 同轮内核日志（stdout 只留 `fns_soak*` 机器可读行的另一证） |
| `soak-mac-host-2h-summary.md` | 长跑归档摘要（`scripts/soak_history.py` 对 macos/host 桶生成，含基线对比列） |
| `configure-ctest-dir.log`／`build-ctest-dir.log` | `build-soak-t`（`FENESTRA_BUILD_TESTS=ON`＋`FENESTRA_ENABLE_SOAK=ON`）的配置与构建原文：**0 条 warning** |
| `ctest-soak-gates.log` | `ctest -R '^soak_'` 在 `build-soak-t` 的 7 例结果（`soak_gate_null` 19.77 s／`soak_gate_host` 94.48 s／五枚锚 19.46–19.51 s）＝注册面有效性的正证据（主流水线默认 `OFF`，不补跑则永不执行）。**本件出自挂链重放后 clean 重编的二进制**（修前 `#89` 间歇红，另存 `anchor-rss-miss-before-phys-footprint.log`） |
| `build-after-fix.log` | 重放后构建原文：`build-soak`（ninja）强制重编全部探针 TU＋`build-soak-t`（make）`--clean-first` 重编，两处 **warning 计数 0**；新鲜度复算（`no work to do`／`Built target`）、源码与二进制 mtime 对照、以及 `4c088bd..d44ec0a` 对本探针的源影响面清单（只有 linux x11 两文件） |
| `python-mutants.md` | 归档门件的三枚变异探针原文（NA→0／`harness_fail` 判式／`MIN_TREND_SAMPLES`）：命中数==1 才落刀、红因＝点名用例 `FAILED (failures=1)`、还原后 `Ran 13 tests`/`OK` 且收尾 md5 与原始一致 |
| `soak-mac-host-rerun-2h.log` | **修后口径（`phys_footprint`）的 ≥2h 长跑原件**：270 行、sha256 `06aaeb13f1a7bc62f17e22e238e73e3d431cb9f7e44726ca26e1832ec0e80b14`。260/260 轮跑满、`verdict=pass decidable=true reasons=`（零红因）、`loop_exit=0 ui_pumped=true`；首段含 wrapper 落的 `fns_soak_binary: sha256=2570e2e0… tree_commit=4cc9f0b` 与末段 **`exit_code=0`**（§2.5 那档缺的退出码实测档在此补齐） |
| `soak-mac-host-rerun-2h.stderr.log` | 同轮 stderr 原文（260 行）。**与 `soak-mac-host-2h.stderr.log` 逐字节相同不是误拷**：每轮 stderr 是不含 label／时刻的固定 warn 行（`{"level":"warn","message":"dialog.wrong_thread",…}`），260 轮同形 ⇒ 两轮流必然同内容；差异证据在 stdout（轮值与 label 不同） |
| `soak-mac-host-rerun-2h-summary.md` | 本轮归档摘要。**其中的 `rss_kb 28849 vs 基线 69836 → -58.7%` 属跨口径合成数字，无物理含义**（`69836`＝修前两条 host 档中值），见下「读法与边界」 |
| `build-rerun-verify.log` | 重跑前的构建新鲜度复核单行原文：`ninja: no work to do.` ⇒ 本轮二进制与 ⑤ 重放后 clean 重编产物同物 |
| `soak-curve-rerun.txt`／`soak-curve-prev.txt` | 同一复算脚本（`WARMUP=6`、RSS 步差 eps 64 KiB）对修后／修前两档长跑的输出：逐通道 first／last／min／median／max／distinct／`longest_rise`＋残留通道取值集合。**`longest_rise` 单位为步**，正文样本数＝步＋1 |
| `rss-caliber-probe.md` | 口径分界的同机最小实测：只读映射触发 64 MiB 文件页 ⇒ `resident_size` +65552 KiB 而 `phys_footprint` +32 KiB；写脏 64 MiB 匿名页 ⇒ 后者才 +65584 KiB。含 `-O1` 死写消除的反锚说明（无读回屏障时两通道纹丝不动）与探针源码内联 |
| `soak-curve.py` | 曲线复算脚本原件（对 `fns_soak: kind=round` 行逐通道出 first／last／min／median／max／distinct／`longest_rise`＋残留取值集合）。口径：`WARMUP=6`、RSS 步差 eps 64 KiB、`kind=teardown` 不进曲线、**`longest_rise` 单位为步**。自证＝`python3 soak-curve.py soak-mac-host-rerun-2h.log` 与 `soak-curve-rerun.txt` 逐字节相同 |
| `soak-run-wrapper.sh` | ≥2h 长跑的外壳脚本：把 `fns_soak_binary: sha256=… tree_commit=…` 与末行 `exit_code=$?` 写进同一 stdout 文件——即 §2.5.1「退出码实测档」的来历 |

## 读法与边界

- **macOS RSS 口径分界**：`soak-mac-host-2h.*`、`gate-null-20s.log`、`gate-host-90s.log`、
  `monotonic-defect-before-fix.log`、`summary-*-short.md` 与 `anchor-rss-miss-*.log` 为
  `task_basic_info.resident_size` 口径（根修前）；其余探针原件（含 `soak-mac-host-rerun-2h.*`）
  为 `task_vm_info.phys_footprint`（根修后）。跨分界的 `rss_kb` 数值**不可直接比大小**（`bench/history/soak.jsonl`
  前三行同属修前口径，第 4 行＝修后首条，分界说明见 `bench/soak/README.md` 字段表）。
  **方向提示**：新口径不计干净 file-backed 驻留页，故宿主档修后带位（22833–31617 KiB）**低于**
  修前（49968–81088 KiB）属口径而非改善；据此归档摘要里修后轮对修前基线的 `-58.7%` 无物理含义，
  不作引用。实测归因件＝`rss-caliber-probe.md`。

- `handles=NA` 是**平台没有取值面**，不是「句柄数为 0」：`fns_soak_meta:` 的 `na=` 字段带原因
  （`no-win32-handle-table`），归档件把它落在 `absent_channels`，不参与比较。
- `notes=live_webview_channel_undecidable:backend_without_close_event` 表示 null 后端关窗不触发
  平台 `closed` 回调、槽位永不拆除，故该通道在 null 档**不可判定**，只由宿主档承担。
- 锚模式的退出码语义与普通档相反方向：`0`＝锚抓住（判定确实会变红），`5`＝锚未抓住（判定退化），
  `3`＝本平台造不出该缺陷形态（记不可判定，绝不记「锚通过」）。
- **本档不构成「全绿」结论**：Windows 与 Linux 宿主面均未跑（`soak-nightly` 未实跑、Windows 无
  桌面会话按 `77` 跳过），且 `4c088bd` 的 `perf (windows-2022)` 比值门红账仍保持红。

## 复现

见 `bench/soak/README.md` 与 `docs/stability.md` §4。入库注意：仓库全局忽略 `*.log`，
本目录原件需 `git add -f`。
