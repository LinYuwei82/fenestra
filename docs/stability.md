# 稳定性履历：模糊测试长跑与应用级长跑

| 项 | 值 |
| --- | --- |
| 首版日期 | 2026-12-06 |
| 框架基线 | `4c088bd`（本文全部实测读数的树根；soak 探针代码＝本车道 `6e91019`／`60c3880`，两条测设根修＝`edce7a8`（macOS RSS 通道口径）／`3c9811b`（趋势比较集剔除时长通道）） |
| 覆盖议题 | #12 模糊测试半边（语料回放＋libFuzzer 长跑）＋ #12 长跑半边（`soak_probe` 曲线） |
| 判定真源 | 模糊测试回放 `tests/fuzz/fuzz_harness.cpp`；长跑阈值 `examples/soak_probe/verdict.cpp`；归档与趋势 `scripts/soak_history.py` |
| 取证方法 | 本机 macOS（arm64）实跑原始 stdout（`docs/evidence/fns-soak-20261206/`）＋ GitHub Actions 运行账（`gh api`，2026-12-06T05:0xZ 实读） |
| 结论边界 | **本页不得被引用为「全绿」**：`4c088bd` 的 `perf (windows-2022)` 比值门红账仍保持红（见 `docs/perf-gate-history-median.md` §6），且下表多行为「未验证／未能确认」。 |

## 0. 状态口径

沿用 [capability-matrix.md](capability-matrix.md) §1 的词表（在用／部分用／未用／未验证／未能确认），
本页另加两个履历级判据：

- **有履历**：存在一次真实运行的产物（Actions run 工件、或入库的原始 stdout 曲线），
  且能回答「哪条提交、什么时刻、用什么方法」。只凭 YAML 或脚本存在不算。
- **跳过 ≠ 通过**：运行环境不具备条件而按退出码跳过（`77`）的格子，一律写「跳过」并注明原因。

## 1. 模糊测试面（#12 WP-A）

### 1.1 语料规模与构成

`tests/fuzz/seeds/`＝**25 个种子、合计 100 KB**（`ls | wc -l` 与 `du -sh` 实测，2026-12-06，
基线 `4c088bd`）。按被 fuzz 的三条面分：

| 面 | 种子前缀 | 数量 | 覆盖的缺陷形态 |
| --- | --- | --- | --- |
| 帧编解码 | `frame_*` | 11 | 魔数／版本／类型非法、声明长度越界、超长声明、截断头、尾部多余、标志位全置、空帧、合法帧 |
| base64 文本通道 | `b64_*` | 8 | 非法字符集、长度非 4 倍数、各种填充位置、非规范编码、空输入、经 base64 的合法帧 |
| cmdgen 解析 | `cmdgen_*` | 6 | 未闭合字符串、NUL 字节、嵌套模板、属性未闭合、行内拼接注入、合法模板 |

判定语义（`tests/fuzz/fuzz_harness.cpp`）：解码成功即要求 `encode → decode` 闭环回到同一
视图（字段逐项相等），文本通道另走 `base64 → decode → 规范化重编码 → 再解` 的同路径复核；
cmdgen 面判据只有一条——任意输入不得崩溃／触发 UB（刻意不对 AST 内容加断言，避免与 parser
真实契约不符造成假红）。

**两个入口的检出面不同（覆盖边界，如实记）**：

- 回放入口 `fuzz_replay_main.cpp` 把返回值当**硬失败**（`mask != 0` → 记 `violated invariants
  mask=0x..` 并以 1 退出），所以逻辑不一致类缺陷由常开门 `fuzz_seed_replay` 检出；
- libFuzzer 入口 `LLVMFuzzerTestOneInput` 对返回值做 `(void)` 丢弃 ⇒ 长跑面**只**能靠
  `-fsanitize=fuzzer,address` 抓内存类缺陷（越界／UAF／泄漏），逻辑不一致在该面不会被视为
  finding。要让它也红，需把返回值改成 `assert`/`__builtin_trap()`——属 #12 模糊测试半边的
  残项，本车道不改（跨车道），只登记（见 §3.7 与交接件）。

### 1.2 批次频率与门层

| 门层 | 载体 | 频率 | 平台面 |
| --- | --- | --- | --- |
| 常开回归 | ctest `fuzz_seed_replay`（`CMakeLists.txt:161`，`FENESTRA_BUILD_TESTS` 内） | 每次 push／PR 的 ci 矩阵 | unix×2＋windows 双配置＋perf 等全矩阵，**三平台** |
| 长跑 | `.github/workflows/fuzz-nightly.yml` | `schedule` cron `17 3 * * *`（UTC，每日一次）＋ `workflow_dispatch` 手填时长，默认每平台 3600 s | `ubuntu-26.04`、`macos-latest` |
| 崩溃固化纪律 | 同 YAML | 跑出 `fuzz-crash-*` 工件必须先固化成 `tests/fuzz/seeds/` 回归用例，才允许收账 | — |

Windows 面**没有** libFuzzer 长跑：libFuzzer 只随 Clang 提供，Windows 回归由常开的
`fuzz_seed_replay` 承担。这是覆盖边界，不是已验证项。

Linux 长跑镜像固定在 `ubuntu-26.04`：`ubuntu-24.04` 的 apt clang 18 因
`__cpp_concepts` 门把 libstdc++ 的 `<expected>` 整头藏掉，模糊测试目标在配置期就编不过
（判例见 issue #12 的 dispatch 首跑红账）。YAML 里保留 `__cplusplus|__cpp_concepts` 探测行
作为反向锚，只打印不拦截。

### 1.3 履历

| 运行 | 事件 | 提交 | 时刻（UTC） | 结果 |
| --- | --- | --- | --- | --- |
| `47526931429` | `workflow_dispatch` | `0df330e` | 2026-12-05T13:47Z–14:49Z | **红（ ubuntu 单侧）**：`fuzz (ubuntu-24.04)` 39 s 内即失败＝编译期 `<expected>` 门；`fuzz (macos-latest)` `success`（61 min 墙钟，含 3600 s 长跑） |
| `47528756651` | `workflow_dispatch` | `8b5b359` | 2026-12-05T14:07Z–15:11Z | **绿**：`fuzz (ubuntu-26.04)` 与 `fuzz (macos-latest)` 双作业 `success`，各自约 60 min 墙钟（≈3600 s fuzz＋构建），无崩溃工件 |
| 定时触发 | `schedule` | — | — | **未跑**：`actions/runs?event=schedule` 全仓 `total_count=0`（2026-12-06T05:0xZ 实测），虽然 workflow `state=active` 且 cron 已到点。低活跃仓库的 schedule 会被 GitHub 延迟或跳过，**不得按「cron 已配＝有履历」引用** |

常开门一侧：`fuzz_seed_replay` 在 ci 矩阵的通过账由 issue #12 的 CI 定账覆盖，**本页未独立
复核该账**（属另一车道的取证），引用前请按 issue #12 的定账评论核对当次 sha。

## 2. 应用级长跑面（#12 长跑半边）

### 2.1 探针契约

`soak_probe`（`examples/soak_probe/`，CMake 选项 `FENESTRA_ENABLE_SOAK`，**默认 OFF**）每轮
跑五个平面，只走 `include/fns/**` 公开 API：

| 平面 | 动作 | 留下的「真跑过」计数 |
| --- | --- | --- |
| invoke | 同步注册表直调＋内置 `window.set_dirty`；异步面经桥接层投真帧（含取消） | `invoke_ok`、`frames`、`pending` |
| event | 8 组订阅/退订成对＋桥接层 `emit_event` 下行 | `events`、`subscribers` |
| 窗口建销 | 真建真开真关（可选真导航与主窗重载），全部经 post 回 UI 线程 | `churned`、`live_windows`、`live_webviews`、`slots` |
| 对话框守卫 | 按 `src/kernel/runtime_dialog.cpp` 的分支顺序逐分支调用 | `fns_soak_dialog` 判定表 |
| 受控子进程 | `shell.execute` 回声＋`shell.spawn` 后 `shell.kill` | `subproc`、`children`、`zombies` |

输出契约：stdout 只有 `fns_soak*` 机器可读行（内核日志留在 stderr）。**读不出的通道写
`NA`，绝不写 0**——0 会把「无增长」判定变成假绿。退出码：
`0` 通过／`2` 超阈值／`3` 不可判定／`4` 起不来／`5` 变异锚未抓住／`64` 用法错误／
`77` 宿主后端无桌面会话（跳过≠通过）。

### 2.2 阈值口径

数值门限对齐 `examples/leak_probe` 与 `scripts/bench_history.py` 的思路，不另发明一套
（真源 `examples/soak_probe/verdict.h`）：

| 通道 | 门限 | 语义 |
| --- | --- | --- |
| RSS | 尾段相对暖机后基线增量 ≤ **24 MiB** | 基线与比较量都取**中位数**，不用末点毛刺。macOS 通道口径＝`task_vm_info.phys_footprint`（见判例 3） |
| fd／线程／句柄 | 增量 ≤ **8／8／32** | 同上 |
| 子进程／僵尸 | **0** 残留 | 双 fork 孙进程由 init 回收，本产品契约即「不留下归属我们的子进程」 |
| `live_windows`／`live_webviews` | 净增 **0** | 长跑末态必须回到稳态 |
| `pending`／`subscribers` | **0** | 有界等待排空后仍不回落即红 |
| 单调段 | 连续 **8** 点严格上升即红；每步容差 64 KiB **只作用于 RSS** | 持平＝平台期（判据要的形状），必须断段 |

两个判据级判例（首轮实跑撞出，非推演）：

1. **单调判据用 `>=` 会把完全平稳的曲线判红**：null 短档实测 20 个样本 `fds` 全为 45，
   却记 `fds_monotonic_run=14`——即暖机 6 点之后的全部剩余样本都被算成单调。原件
   `docs/evidence/fns-soak-20261206/monotonic-defect-before-fix.log`（2026-12-06T04:16Z）。
   改为严格上升＋计数型通道 eps 归 0 后，同档还原轮回绿（`gate-null-20s.log`）。
2. **null 后端的 `live_webviews` 不可判定**：空后端关窗不触发平台 `closed` 回调、槽位永不
   拆除，`create 不关` 的缺陷形态在该档根本观测不到。因此该通道在 null 档写
   `notes=live_webview_channel_undecidable:backend_without_close_event`，宿主档才参与判定。
3. **macOS 的 `resident_size` 会被内存压缩打回去，用它当 RSS 门＝锚间歇漏抓**：`rss` 锚每轮
   真实驻留 4 MiB 写入内存，`soak_anchor_rss` 却在复跑时出现 `caught=false verdict=pass`，
   曲线中后段从 `rss_kb=59328`（round 11）塌到 `17968`（round 19）——`task_basic_info.resident_size`
   不含压缩页，系统把成块的零值页压缩掉之后，探针看到的现象是「驻留在下降」。
   原件 `docs/evidence/fns-soak-20261206/anchor-rss-miss-before-phys-footprint.log`
   （2026-12-06T07:1xZ 实跑，md5 `bf23a2c87be12a68d4a59d08d09f35e2`）。根修＝macOS 通道改取
   `task_vm_info.phys_footprint`（dirty＋compressed＋swapped，与 Instruments／活动监视器同
   口径），取不到时仍保持 `NA`。修后（挂链重放后 `--clean-first` 重编的最终二进制）连测：直接跑
   锚 3 次全 `caught=true`／`rc=0`（`rss_growth=48032／48568／48392>24576`、
   `rss_monotonic_run=14`，原件 `anchor-rss-repeat-{1,2,3}.log`），经 ctest 注册面再跑 3 次全
   `Passed`（19.46／19.47／19.47 s，原件 `ctest-anchor-rss-3x.log`）。

### 2.3 平台 × 后端档位 可跑性矩阵

| 平台 | 后端档 | 可跑性 | 证据／缺口 |
| --- | --- | --- | --- |
| macOS | `null` | **已验（短档）** | `gate-null`：`verdict=pass`，2026-12-06T04:17Z，`4c088bd`＋harness `6e91019`；`handles=NA`（无 Win32 句柄表）属预期 NA |
| macOS | `host`（真 WKWebView＋真窗口） | **已验（短档＋≥2h 长跑）** | `host-check` 90 s：`verdict=pass`、退出码实测 `rc=0`，2026-12-06T04:19Z，`loop_exit=0 ui_pumped=true`、`live_windows=1 live_webviews=1`、轮次间线程 18–23 波动→拆除后补样 8；260 轮长跑账见 §2.5 |
| Linux | `null` | **未验证** | 本机不产 Linux 读数；`soak-nightly` 的 ubuntu 作业含 Xvfb 但**未实跑**（§2.6） |
| Linux | `host`（X11/GTK） | **未验证** | 本车道从未在 Linux 上编译过 `soak_probe`；且 X11 面另有 #27 的 1px webview 缺陷在跟踪。即便走 `xvfb-run`（合成 X display，窗口可建，`77` 不触发），Xvfb 截图恒白＝不给像素证据、也无真合成器 ⇒ 该档长跑结论最多到「不死、不滞留」级，不等于真桌面验收（取证手法见远程测试机档） |
| Windows | `null` | **未验证** | 未在 windows runner 上跑过；`handles` 通道在 Win 侧才有取值面，本轮完全未采到数 |
| Windows | `host` | **未验证（预期落点＝跳过）** | 探针侧契约：宿主后端 `initialize()` 失败 ⇒ 记 `no_desktop` 并退 `77`（`examples/soak_probe/round.cpp:143`，归因按后端档位而非显式桌面会话探测）。GitHub hosted runner 无可交互桌面会话，预期走该分支；**但 Windows 上一次都没真跑过**，故该行是「契约＋预期」而非实测账，且真实落点也可能是别的错误形态。夜跑矩阵里此格无论哪种都**不计入通过** |
| 真机三端（Win200／Debian13／macOS 物理机） | `host` | **未验证** | 长跑本体从未在真机跑过；`--dialog-native`（真弹模态面板）需人工值守，属真机面而非 CI 面 |

### 2.4 变异锚：判定不是恒绿的证据

仓库纪律＝「必红」须变异实测。五枚锚（`--anchor <形态>`，null 后端 20 s 档）在
2026-12-06T07:49Z–07:53Z 对**挂链重放（`rebase --onto github/main`，新顶 `d44ec0a`）之后
`--clean-first` 重编的最终二进制**重跑一遍（首轮 04:18Z–04:19Z 的读数是
`resident_size` 口径，`rss` 锚当时也抓住但存在 §2.2 判例 3 的间歇漏抓），全部 `caught=true`
且退出码实测 `rc=0`，**红因落在点名通道**（别处变红不算抓住）：

| 锚 | 注入的缺陷形态 | 重测 `reasons`（本轮入库原件） | `fns_soak_anchor` 行 |
| --- | --- | --- | --- |
| `rss` | 每轮驻留一块已写入内存 | `rss_growth=48064>24576;rss_monotonic_run=14` | `caught=true expected=red verdict=fail` |
| `slot` | 每轮建窗不关 | `live_window_growth=19` | `caught=true expected=red verdict=fail` |
| `handle` | Windows 内核事件句柄驻留；POSIX 无该面 ⇒ 同形状改挂线程 | `threads_growth=12>8;threads_monotonic_run=14` | `caught=true expected=red verdict=fail` |
| `fd` | 每轮保留一个 `dup` 描述符（POSIX-only） | `fds_growth=25>8` | `caught=true expected=red verdict=fail` |
| `zombie` | 子进程退出不回收（POSIX-only，需 `FNS_SOAK_DEBUG_ZOMBIE`） | `children_residue=20;zombie_residue=19` | `caught=true expected=red verdict=fail` |

`rss` 锚另有两个独立通道的复算：直接跑 3 次全 `caught=true`／`rc=0`
（`rss_growth=48032／48568／48392`，原件 `anchor-rss-repeat-{1,2,3}.log`）、经 ctest 注册面再跑
3 次全 `Passed`（19.46／19.47／19.47 s，原件 `ctest-anchor-rss-3x.log`）。
`zombie_residue=19`（首轮 20）＝末轮子进程在采样瞬间尚未转为 `Z` 的时序抖动，`children_residue=20`
才是该锚的门因。

`caught=true` 即探针按契约退 `0`（`fns_soak_anchor:` 行的判定值本身入库，退出码不再单列，
避免留下无法回读的主张）。

平台造不出某缺陷形态时，锚输出 `caught=NA` 并退 `3`（不可判定），**绝不写「锚通过」**。
四判据齐：刀落上／无新编译警告／红因命中点名通道／还原后同档回绿。

归档侧另有三枚同规变异探针（`scripts/soak_history.py`）：把「NA 折算成 0」会让
`test_na_channel_never_becomes_zero` 变红；把 `harness_fail` 判式改掉会让
`test_harness_fail_is_hard_red` 变红；把 `MIN_TREND_SAMPLES` 从 5 改成 1 会让
`test_few_history_samples_warn_only` 变红——三次变异后还原均 13/13 通过（含本轮新增的
`test_run_length_metrics_do_not_trend`）。三次变异的原文（命令／红用例名／还原复算）见
`docs/evidence/fns-soak-20261206/python-mutants.md`。

#### 2.4.1 dated 复核（2026-12-08 · macOS 的 `fd` 通道此前测的是**容量档**，不是在用描述符数）

`soak-nightly` 首跑（run `47723320424`，@`b14dac3`，2026-12-07T00:34:42Z）在 macOS 上给出
`fns_soak_anchor: mutate=fd caught=false expected=red verdict=pass`（`anchor_fd exit=5`）
＝§2.4 那行 `caught=true` **在同档下不可复现**。回源到取样实现：`proc_pidinfo(pid, PROC_PIDLISTFDS,
0, nullptr, 0)` 在 macOS 上不返回真实需求量，返回的是**按 fd 表容量分档**的字节数，换算值只在跨档
瞬间跳变。本机（arm64／Release）独立探针，20 次 `dup(STDERR_FILENO)`：

| 轮次 | 0 | 1 | 2 | 4 | 9 | 14 | 19 | 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 空缓冲探测（旧码口径） | 45 | 45 | 45 | 45 | 45 | 45 | 45 | 45 |
| 传真缓冲探测（新码口径） | 3 | 4 | 5 | 7 | 12 | 17 | 22 | 23 |

- §2.4 的归档原件 `anchor-null-fd.log` 逐行正是这一形状：round 0–18 恒 `fds=45`，**round 19 跳到
  70**（容量升档）⇒ `fds_growth=25>8` 属**撞档运气**而非在用数增长；nightly 那本基线在 `170` 档、
  20 轮未跨档，同一枚锚就 `caught=false`。两处读数同源于同一失真，不是环境差异。
- 修法＝`examples/soak_probe/sample.cpp` 新增 `count_fds_mac()`：传真实缓冲，只有返回量填满缓冲才
  扩容重试；读不出仍记 NA（绝不按 0 参与门限）。`sample.h` 的口径注释同步（并顺带订正那句残留的
  `TASK_BASIC_INFO.resident_size`——RSS 早在 `2cfbba8` 已改 `phys_footprint`）。
- 修后复测（同档 `--platform null --duration 20 --interval 1`）＝五枚锚**全部** `caught=true`／
  `rc=0`，`fd` 锚红因点名通道＝`fds_growth=12>8;fds_monotonic_run=14`；常规 `null` 档 40 s
  `rc=0 verdict=pass`＝真读数不造成假红；`host` 档 60 s 退 `3`＝`insufficient_samples=6`，属样本
  不足而非红。
- **履历口径影响（历史件一字不改）**：`bench/history/soak.jsonl` 四条 mac 记录的
  `fds`／`fds_last`／`fds_peak` 全是 `45.0`＝容量档常量。故 §2.5／§2.5.1 两条 ≥2h 长跑里的
  「fd 稳定」只能读成**260 轮内未跨容量档**，不等于无 fd 泄漏；同两轮的 RSS／线程／子进程／槽位
  通道为真读数，其结论不受该格影响。修后口径的 mac fd 曲线自下一轮长跑起重开。

### 2.5 ≥2h 长跑曲线账（macOS 宿主档，**修前口径 `resident_size`**，已收）

```
./build-soak/soak_probe --platform host --duration 7800 --interval 30 \
    --label mac-host-20261206 --churn-windows 2 --reload-main --log-level warn
```

| 项 | 值 |
| --- | --- |
| 时刻 | 2026-12-06T04:57Z 起，07:06Z 终（UTC，`fns_soak_meta: started=` 与文件 mtime 对齐） |
| 轮次 | **260／260 跑满**（30 s 节拍，无掉样） |
| 判定 | `fns_soak_summary: verdict=pass decidable=true rounds=260 reasons=`（**零红因**）、`notes=channel_na_expected:handles=no-win32-handle-table` |
| 宿主循环 | `loop_exit=0`、`ui_pumped=true`；`fns_soak_probe: runtime_up=true ui_thread_identity=true windows=521` |
| RSS | 暖机后（round ≥ 6，254 样）首样 77024 → 末样 52304 KiB；该窗口 min 49968／中值 53368／峰 81088，含暖机段全程 max 84240；最长严格上升段（步差 > 64 KiB）＝**6 个样本**＜门限 8 ⇒ 24 MiB 增量门与单调段门均未触发。**注意口径**：本轮 RSS 仍为 `resident_size`（phys_footprint 根修在其后，见 §2.2 判例 3），故该曲线与后续轮次不可直接比大小 |
| fd | 260 个样本**全为 45**（严格上升段 0） |
| 线程 | 18–25 振荡，中值 20，最长上升段 **4**；拆除后补样回落到 **5** |
| 残留 | `children=0`／`zombies=0`／`pending=0`／`subscribers=0`／`dialog_bad=0`：**260 个样本无一例外** |
| 对象图 | `live_windows=1`、`live_webviews=1` 全程恒定（净增门限 0 成立）；`slots` 3→521＝轮次×2，属后端设计语义（槽位向量只增不减），**不作泄漏判据** |
| 工作量证据 | `invoke_ok=520`、`events=2080`、`churned=520`、`subproc=260`、`frames=1040`；对话框判定表 `wrong_thread=260 invalid_rejected=260 not_found=260 unexpected_accept=0 native=false` |
| 原件 | `docs/evidence/fns-soak-20261206/soak-mac-host-2h.log`（stdout 267 行）＋同名 `.stderr.log`＋归档摘要 `soak-mac-host-2h-summary.md` |
| 退出码 | 长跑本体由后台 shell 启动，`$?` 未落盘 ⇒ **退出码未留实测档**；终态正证据取 `fns_soak_summary` 行本身（契约：`pass ∧ decidable ⇒ 0`）。**同源文件的 ctest 门 7 例全 `Passed`**（长跑后重建的二进制，见下）补上了「探针按契约退 0」这一环 |
| ctest 门 | `build-soak-t`（`FENESTRA_BUILD_TESTS=ON`＋`FENESTRA_ENABLE_SOAK=ON`，全量重编 **0 警告**，见 `build-after-fix.log`）：`ctest -R '^soak_'` ＝**7/7 Passed**（`soak_gate_null` 19.77 s／`soak_gate_host` 94.48 s／五枚锚 19.46–19.51 s），原件 `ctest-soak-gates.log`。此前该注册从未被执行过（夜跑未跑、主流水线默认 OFF），故补跑＝注册有效性的正证据。**该原件出自挂链重放后的最终二进制**：首次补跑（修前口径）时 `#89 soak_anchor_rss` 间歇 `Failed`（`caught=false`），由此挖出 §2.2 判例 3；失败原样另存 `anchor-rss-miss-before-phys-footprint.log` 未删 |

本轮长跑另撞出一条**归档门自身的测设缺陷**（已根修）：`slots` 原在趋势比较集里，
260 轮档对 18 轮基线报 `+1885% ⚠️`。该通道＝轮次数 × `churn_windows`，与时长成正比而与
资源滞留无关，用它做趋势会让「跑得更久」恒定判成劣化。修法＝把 `slots` 退出
`TREND_METRICS`（仍归档），并加一条端到端反向锚 `test_run_length_metrics_do_not_trend`
（轮次 ×10、`slots` 同步放大，其余通道逐字相同的长跑在 `--block-regression` 下必须不红
也不告警）。

同轮补跑 ctest 还挖出**第二条测设缺陷（探针侧）**：macOS 的 RSS 通道原取
`task_basic_info.resident_size`，该口径不含压缩页，`rss` 锚在真驻留 4 MiB/轮的情况下被内存
压缩反向打回（59328→17968 KiB）⇒ 门件间歇漏抓、注册面间歇红。根修＝改取
`task_vm_info.phys_footprint`（§2.2 判例 3），修后 §2.4 五枚锚与 7 例注册面全部重跑归档。
**因此本行 260 轮曲线的 RSS 数字与后续轮次跨口径**：历史件的 `rss_kb` 分界已写进
`bench/soak/README.md` 字段表，跨分界比较只会走换代告警，不会被当作拦截依据。

**结论边界**：这是**单平台单档一次**的曲线账，不构成平台矩阵结论；Windows／Linux 宿主面
仍为「跳过／未验证」（§2.3），趋势门的历史样本数也未达标（§2.6）。**dated 2026-12-06**：本节
RSS 属修前口径，重取账已同日走完 ⇒ 新口径引用一律以 §2.5.1 为准，本节数字只作历史留存。

### 2.5.1 修后口径（`phys_footprint`）重取账（macOS 宿主档，已收）

2026-12-06T08:36:03Z–10:45:43Z 在本机绝对空闲窗口独占重跑（与 ctest／perf／体积读数串行），
参数与 §2.5 逐字相同，仅 label 换为 `mac-host-rerun-20261206`：

```
./build-soak/soak_probe --platform host --duration 7800 --interval 30 \
    --label mac-host-rerun-20261206 --churn-windows 2 --reload-main --log-level warn
```

**本轮起用 wrapper 落退出码**（起跑前写 `fns_soak_runner: start=… exit_code_pending`，命令返回后
写 `fns_soak_runner: end=… exit_code=$?`），并把二进制 sha256 与 `tree_commit` 同批写入日志首段
——补上 §2.5「`$?` 未落盘」那条残项。

| 项 | 值 |
| --- | --- |
| 被测二进制 | `build-soak/soak_probe`，sha256 `2570e2e0e9cd23326aed80bc6415cb7bc0ceeaa3452b7cb631c6805a2380fff7`，`tree_commit=4cc9f0b`；构建复核＝`build-rerun-verify.log` 单行 `ninja: no work to do.` ⇒ 与 §2.4 锚／§2.5 ctest 那批「重放后 clean 重编」的产物同源同物 |
| **归档 `commit` 归属** | `--commit 4cc9f0b`＝**被测码所在树**（长跑证据的第一性原理＝测什么写什么）。与本页记账基准 `758ac8b` 的差笔＝后者那一笔纯 docs i18n，**被测码同源**，故该读数对 `758ac8b` 树同样成立 |
| 轮次 | **260／260 跑满**（30 s 节拍无掉样：`round_lines=260`、`last_round=259`、暖机后 254 样） |
| 判定 | `fns_soak_summary: verdict=pass decidable=true rounds=260 reasons=`（**零红因**）、`notes=channel_na_expected:handles=no-win32-handle-table` |
| **退出码** | **`exit_code=0` 原文在档**（`fns_soak_runner: end=2026-12-06T10:45:43Z exit_code=0`），另有同轮 `meta` 行 `loop_exit=0 ui_pumped=true` ⇒ 契约退 0 由「推断」转为**实测** |
| RSS（**新口径全程首档**） | 暖机后 254 样：首样 22833 → 末样 28609 KiB；min 22833／中值 28849／max 31617，`distinct=177`（含暖机段全程 min 20545＝round 0，max 仍 31617＝round 213）。**最长严格上升段＝6 步 / 7 个样本**（round 135→141，28241→30001），＜门限 8 样 ⇒ 单调段门未触发。增量门同样未触发：末样−暖机后首样 **5776**、峰−暖机后首样 **8784**，均 ≤ 24576 KiB。带内振荡而非缓升的三证：线性拟合斜率 **6.99 KiB/轮**（254 窗外推 +1767 KiB）、分段均值 27704→29377→28994（前升后平）、round 213 见峰后 5 样回落至 27281 |
| fd | 260 样**全为 45**（`distinct=1`，严格上升 0 步） |
| 线程 | 暖机后 17–23 振荡，中值 20，最长上升段 **2 步 / 3 样**；拆除后补样回落到 **5** |
| 残留 | `children=0`／`zombies=0`／`pending=0`／`subscribers=0`／`dialog_bad=0`：**260 样取值集合只有 `{0}`** |
| 对象图 | `live_windows=1`、`live_webviews=1` 全程恒定（净增门限 0）；`slots=521`＝轮次×2，后端语义只增不减，**不作泄漏判据**；`fns_soak_probe: runtime_up=true ui_thread_identity=true windows=521` |
| 工作量证据 | `invoke_ok=520`、`events=2080`、`churned=520`、`subproc=260`、`frames=1040`、`dialog_bad=0`（与 §2.5 逐项相同＝两轮做的事一样多） |
| 复算件 | `soak-curve-rerun.txt`／`soak-curve-prev.txt`＝同一脚本（`WARMUP=6`、RSS 步差 eps 64 KiB）分别对两档原件的输出。**口径提示**：该脚本 `longest_rise` 单位为**步**，§2.5 表内写的是**样本数**＝步＋1；两档均已按此换算写明 |
| 原件 | `soak-mac-host-rerun-2h.log`（270 行，sha256 `06aaeb13f1a7bc62f17e22e238e73e3d431cb9f7e44726ca26e1832ec0e80b14`）＋同名 `.stderr.log`（260 行）＋归档摘要 `soak-mac-host-rerun-2h-summary.md`＋`build-rerun-verify.log` |

#### 与 §2.5（修前口径）对照

| 通道 | §2.5 修前（`resident_size`，`@60c3880` 树） | §2.5.1 修后（`phys_footprint`，`@4cc9f0b` 树） | 可比性 |
| --- | --- | --- | --- |
| RSS 暖机后带位 | 49968–81088 KiB（中值 53368；含暖机 max 84240） | 22833–31617 KiB（中值 28849） | **不可比大小**（成因见下） |
| RSS 走势 | 末样比暖机后首样低 24720 KiB（缓降） | 末样高 5776 KiB（前升后平） | 跨口径不作趋势 |
| 最长严格上升段 | 5 步／6 样（round 56→61） | 6 步／7 样（round 135→141） | 判据可比：**均未达 8 样门**（修后更逼近门限但仍不触发） |
| `fds` | 恒 45 | 恒 45 | 可比：同常值 |
| 线程 | 18–25，中值 20，3 步／4 样 | 17–23，中值 20，2 步／3 样 | 可比（与内存口径无关） |
| 残留五通道 | 全 0 | 全 0 | 可比 |
| `live_windows`／`live_webviews` | 恒 1 | 恒 1 | 可比 |
| 判定／轮次 | `pass` 零红因，260/260 | `pass` 零红因，260/260 | 可比 |
| **退出码档** | **缺**（后台 shell 起，`$?` 未落盘） | **`exit_code=0` 在档** | 本轮补上（§2.5 残项已闭合） |

**量级差异的口径归因（同机实测，非推断）**：`phys_footprint` 常被读成「`≥ resident_size`」，
两通道真正的分离面不是压缩页而是**干净 file-backed 页**——`resident_size` 计入、
`phys_footprint` 不计入。最小编程实测（原件 `rss-caliber-probe.md`）：只读映射并逐页触发
64 MiB 文件页 ⇒ `resident_size` 992→66544 KiB（+65552），`phys_footprint` 752→784 KiB（+32）；
再写脏 64 MiB 匿名页 ⇒ `phys_footprint` 才 784→66368 KiB。宿主档含大量 dylib／WebContent
映射页，旧口径把这块算进读数、新口径不算 ⇒ **修后带位更低与该口径一致**，既不代表内存行为
改善，也不代表上轮读数失真。该实验只证成因与方向，不做带位定量换算。

**据此，本轮归档趋势表的 `rss_kb 28849 vs 基线 69836 → -58.7%` 一行无物理含义**：`69836` ＝
修前 macos/host 两行（短档 86304／首轮长跑 53368）的中值合成，与本轮新口径属**不同基线族**。
修后口径的同桶样本目前仅本轮 1 条，`MIN_TREND_SAMPLES=5` 未达 ⇒ 趋势门仍只告警；跨分界比较
一律走换代告警，不作为拦截依据（分界说明已写进 `bench/soak/README.md` 字段表）。

**结论边界**：本档＝修后口径的**首条且唯一一条** ≥2h 曲线账，单平台单档一次，不构成平台矩阵
结论，也不得被读成「RSS 相对上轮下降」。Windows／Linux 宿主面仍为「跳过／未验证」（§2.3），
`perf (windows-2022)` 红账保持红（§2.6.1）。

### 2.6 履历（长跑侧）

| 项 | 状态 |
| --- | --- |
| 本机短档（null 20 s／host 90 s） | **有履历**：两条真账已入 `bench/history/soak.jsonl`（`@4c088bd`，均 `pass`） |
| 本机 ≥2h 长跑（**修前口径**） | **有履历**：mac-host 260 轮 `pass`，已归档为 `soak.jsonl` 第 3 行（`@60c3880`），曲线原件＋摘要入库（§2.5）。其 RSS 为 `resident_size`，**只作历史读数留存，不作新口径基线** |
| 修后口径的 ≥2h 长跑账 | **有履历**（2026-12-06 重取已走完）：`mac-host-rerun-20261206`，`phys_footprint` 口径，260/260 轮 `pass` 零红因、**`exit_code=0` 原文在档**，归档为 `soak.jsonl` 第 4 行（`--commit 4cc9f0b`＝被测树；与记账基准 `758ac8b` 差一笔纯 docs，被测码同源）。曲线账＋与修前档的对照见 §2.5.1。**该桶新口径样本仅 1 条**，趋势门未达标，跨口径的 `-58.7%` 不作数 |
| ctest 注册面 | **有履历**：`build-soak-t`（`TESTS=ON`＋`SOAK=ON`，重放后 clean 重编 0 警告）`ctest -R '^soak_'` 7/7 `Passed`，原件 `ctest-soak-gates.log`；首次补跑（修前口径）的 `#89` 间歇红另存 `anchor-rss-miss-before-phys-footprint.log` |
| 五枚锚（探针侧非恒绿） | **有履历**：挂链重放后最终二进制重跑，5/5 `caught=true`／`rc=0`，原件 `anchor-null-{rss,slot,handle,fd,zombie}.log`（§2.4） |
| 归档门三枚变异探针（门侧非恒绿） | **有履历**：`python-mutants.md`——各枚只让点名用例 `FAILED (failures=1)`，还原后 `Ran 13 tests`/`OK`，收尾 md5 与原始一致 |
| `soak-nightly` dispatch／schedule | **仍未跑**（push 前该 YAML 只存在于本车道分支，故原记「未 push」）。**dated 2026-12-06 推送后复核**：workflow 已在主干登记（api id `205224183`，`name=soak-nightly`，`state=active`，**`total_count=0`** 条运行记录），但 cron `30 5 * * *` 的当日时点早于本次 push（07:52Z），故首个自然触发要等次日；dispatch 未手跑 ⇒ 履历**仍写「未跑」**，不得凭登记状态称有账 |
| 趋势门累计 | **未达门**：同桶（macos/host）历史 3 条（短档＋修前长跑＋修后重取），且其中只有 1 条属修后口径＝有效基线族更薄；`null` 桶 1 条。`MIN_TREND_SAMPLES=5` 以下一律降级为告警，故该门本轮只产出告警行，不构成拦截依据 |
| 主流水线 | 未拦截：`FENESTRA_ENABLE_SOAK` 默认 `OFF`，ci 矩阵不编译也不注册 soak 用例；quality job 只新增 `test_soak_history.py` 这一步纯 Python 契约回归。**已获 CI 实测补强**（见下条 push 定账）：`windows` job 的 ctest 注册 **88 例中无 `soak_`**、该 job 日志全文 grep `soak` **0 命中** ⇒ 「默认 OFF ⇒ 主流水线零影响」由主张转为实测；`quality` 作业含新步仍 `success` |
| 本链上主干后的首本 CI 定账（`@4cc9f0b`） | **五绿一红**：`quality`／`windows`／`unix (macos-latest)`／`unix (ubuntu-24.04)`／`perf (ubuntu-24.04)` ＝ `success`，`perf (windows-2022)` ＝ `failure`（**§6 那条测设缺陷的又一枚自然样本，非本链引入**，判据见 §2.6.1）；`docs` run `deploy` ＝ `success`；`Release` run ＝ `meta`／`macos`／`linux`／`windows` 全 `success` 且 **`publish => skipped`**、两侧 0 tag 指向该 sha |
| 同链第二本定账（`@758ac8b`，dated 2026-12-06T10:5xZ 实读） | **CI 七面全 `success`**（`quality`／`windows`／`unix ×2`／`perf ×2`／`bench-history`，run `47626129392`）＝§2.6.1 那条「第 5 本自然样本」的 per-job 收口；`docs` run `47626129395` ＝ `completed/success`（**run 级**，本轮未逐 job 展开）；`Release` run `47626129409` ＝ `meta`／`windows`／`linux`／`macos` 全 `success` 且 **`publish => skipped`**；tag 面 api 列 72 枚解引用后 **0 枚指向该 sha**，gitee 侧 `ls-remote --tags` 亦 0。另：`bench-history` 本轮真跑（非连坐 skip）＝§2.6.1 的窗口序列断点已接上——该分支提交 `80495e3`（08:10Z）追加两行、`commit` 字段均为 `758ac8b`（慢窗行 `asset 22182.8／ctrl 22143 → 1.00`，快窗行 `700.7／498.1 → 1.41`）。**但这不是「全绿」**：`perf (windows-2022)` 在 `4c088bd`／`4cc9f0b` 的两本红账**不被后续绿本覆写**，红账仍挂 §2.6.1 |
| 本链修后口径档上主干后的定账（`@7bced33`，dated 2026-12-06T11:09Z 直读） | **CI per-job 七面全 `success`**（run `47641285938`，11:09:18Z 落定）：`quality`／`windows`／`unix (macos-latest)`／`unix (ubuntu-24.04)`／`perf (ubuntu-24.04)`／`perf (windows-2022)`／`bench-history`。本车道那一步 `Run soak gate script tests` ＝ `completed/success`（11:02:2xZ step 级实读，同 job 内 `Check 500-line limit`／`Check formatting` 亦 success）；`docs` run `47641285919` ＝ `completed/success`；`Release` run `47641285772` ＝ `meta`／`macos`／`linux`／`windows` 全 `success` 且 **`publish => completed/skipped`**；tag 面轻量＋annotated 解引用后 **0 枚指向该 sha**，gitee `ls-remote --tags` 亦 0。`perf (windows-2022)` 这本绿＝§2.6.1 序列的**第 6 本**（`4c088bd` 红→`f103434` 绿→`d44ec0a` 绿→`4cc9f0b` 红→`758ac8b` 绿→`7bced33` 绿），按同一口径**不覆写**两本红账。windows job 的「ctest 88 例无 `soak_`＋日志 grep `soak` 0 命中」本轮**未重新取日志**，口径沿用 `@4cc9f0b` 的实测条 |

#### 2.6.1 push 定账的日志判据（dated 2026-12-06T07:52Z–08:20Z，sha `4cc9f0b`）

红面原文（run `47625334520`，job `perf (windows-2022)`，步 6 `Benchmark and size budget`）：

```
bench_history: 检测到性能回归：asset_ns / asset_over_ctrl / metrics_ns / startup_us
bench_history: BLOCKED——asset/ctrl 比值超历史中值容忍（真回归形态，非池级慢窗）
| asset_over_ctrl | 3.17 | 1.17 | +170.8% ⚠️ |   | asset_ns | 4523.70 | 1304.65 | +246.7% ⚠️ |
| startup_us | 546.72 | 345.96 | +58.0% ⚠️ |     | ctrl_memcpy_ns | 1425.50 | 1139.30 | +25.1% |
build-perf/Release/fns_bench.exe: 805888 bytes (limit 3145728) → OK: binary within size budget
```

同 job 三轮原值：`asset_ns` ＝ **1849.0／4523.7／4567.8**（极差 2.47×），`ctrl_memcpy_ns` ＝
**1464.2／1425.5／1410.9**（极差 3.6%）⇒ 逐行配对比值 1.26／3.17／3.24，**中值落慢侧 3.17** >
窗口中值 1.17 × 1.30 ＝ 1.52 ⇒ `exit 1`。

**归属＝`docs/perf-gate-history-median.md` §6 的测设缺陷，非本链引入**，三证：

1. **被测码路径 diff 为空**：`git diff --name-only d44ec0a..4cc9f0b` 过滤 `^src/|^include/|^bench/|^tools/|bench_history.py`
   ＝ 0 命中（本链新增的 `bench/history/soak.jsonl`／`bench/soak/README.md` 不在 perf 门读取面——该步只读
   `bench/history/history.jsonl`）；且 `fns_bench.exe` 与父顶**同尺寸 805888 字节**。
2. **形状命中 §6 两条定位**：本 job 的 ctrl 相对父顶 468→1425（≈3×）＝池级慢窗，asset 在其上再 2.5×，
   且轮 1 的 1849 落回历史正常带＝§6 第 1 条（分配器／页压力型慢窗只放大 asset，比值不豁免）＋第 2 条
   （3 样本双峰时「逐行配对取中值」失稳）。§6 修法候选 a／b／c 仍按裁定**挂起另笔**，本页不据此放宽断言。
3. **父顶对照面同 workflow 全绿**：`d44ec0a`（run `47623564469`，07:38Z）per-job **7/7 success**，其三轮
   `asset_ns` 736.2／580.3／584.7 对 `ctrl` 621.4／468.5／474.0 → 比值 1.19／1.24／1.23，中值 **1.23**
   对窗口中值 1.15（+7.2%）＝绿。父顶绿不被本行覆写，本行红也不被父顶绿否证。

**样本计数（以 sha 为准，避免编号歧义）**：该门 §6 以来的自然样本序列＝`4c088bd` 红 → `f103434` 绿 →
`d44ec0a` 绿 → `4cc9f0b` 红，故本轮＝**第 4 本 push 样本／「同 job 单通道双峰误拦」形态的第 2 枚红**
（首枚＝`4c088bd`）。**`perf (windows-2022)` 红账保持红**，§3 缺口第 6 条口径不变，本页任何段落不得被
读成「稳定面全绿」。

两条同轮补账（08:0xZ–08:2xZ 实测）：

- **`bench-history` 作业的 `skipped` ＝ 连坐，非独立红**：该作业 `needs: perf` 且无 `always()`
  （`.github/workflows/ci.yml` 内 `bench-history: needs: perf` 块），故 `perf (windows-2022)` 一红它整作业
  不启动（API 侧 `started_at 08:02:41Z > completed_at 08:02:40Z` ＝从未真跑）。父顶 `d44ec0a` 该作业
  `success`。附带影响：**本轮没有新 bench 样本回写 `bench-history` 分支**，窗口中值不因这红而位移。
- **第 5 本自然样本＝同树转绿**：本链上主干后另一会话在其上又推 `758ac8b`（纯 docs i18n，`4cc9f0b` 是其
  祖先），其 run `47626129392` 的 `perf (windows-2022)` ＝ **success**（08:06Z 起，晚本红 4 分钟、同 runner
  池）。同码不同窗 ⇒ 间歇型补强；但按 §6.1 口径，「后一本绿」**不反驳**「同 job 单通道双峰」这一缺陷形态，
  也**不覆写** `4cc9f0b` 这本红账——它只是序列里的第 5 本（绿）。

### 2.7 挂链重放与读数归属（dated 2026-12-06T07:4xZ–07:5xZ）

本车道原五笔基线为 `4c088bd`，为并入两侧主干现顶（实测 `github`／`origin` 的 `main` 同为
`d44ec0a`，领先旧基线 29 笔）整体重放：`git rebase --onto github/main 4c088bd`，**无冲突**
（新顶在 `CMakeLists.txt` 上只有 `de61fd4` 的 2 行，与本车道 93 行纯新增块不相邻）。

- 等价性判据＝逐笔 `git patch-id --stable` 与重放前**全同**：`6e91019→ab6f122`／
  `60c3880→9a6eab6`／`edce7a8→2cfbba8`／`3c9811b→e14a670`／`464f2d9→718376d`（旧 sha 只留在本地
  备份分支 `backup-soak-pre-rebase`，不进任何远端历史）。
- **原件里的 sha 字段不改写**：`bench/history/soak.jsonl` 各行的 `commit`、以及长跑／短档日志的
  运行时刻，记录的是读数实际发生的树（重放前）；等价性由本节 patch-id 承担，不做追溯替换。
- 新顶对本探针的**源影响面为 0**（`4c088bd..d44ec0a` 在 `src/`＋`include/` 内只动了
  `src/platform/linux/x11_{webview.cpp,h}`，mac 不编译该 TU），故修前修后的 mac 读数不因重放而变。
- 尽管如此，探针侧全部原件仍按重放后 `--clean-first` 重编的最终二进制**整批重跑替换**
  （五枚锚＋`anchor-rss-repeat-*`＋`ctest-soak-gates.log`＋`ctest-anchor-rss-3x.log`＋
  `build-after-fix.log`），读数以 §2.4／§2.5 为准；纯 Python 侧不受影响（
  `scripts/soak_history.py` 重放前后 md5 同为 `9ebd0a9ac4772fc770508285f076ead5`，三枚变异探针
  结论照旧成立）。

### 2.8 `soak-nightly` 首跑账＋两处作业缺陷（dated 2026-12-08）

**§2.6 那行「`soak-nightly` 仍未跑」的读数自此被覆写**（原行不删，按追加纪律留档）：该流水线
**已真实触发过一次**，只是两行元数据失真＋首跑本身把作业侧两处缺陷显形，故不能读成「有长跑账」。

- **触发事实**：run `47723320424`，`event=schedule`，`head_sha=b14dac3`，起于
  2026-12-07T00:34:42Z，三平台 job 各自落账（`fail-fast: false`）。**本轮无一条 ≥2h 长跑曲线成立**。
- **元数据订正（回源实测，非推断）**：§2.6 原记 workflow api id `205224183`＝现测 **404 不存在**，
  `Soak nightly` 的真 id＝**`442785621`**；原记 cron `30 5 * * *`＝与仓内原文不符，自创建笔
  `9a6eab6` 起至现顶一直是 **`37 18 * * *`**（`git show` 复核，从未改过）。实际首跑时刻比 18:37Z
  晚约 6 h＝GitHub schedule 触发延迟，属平台侧现象，**不据此改 cron**。

三平台逐面（jobs 端点实读）：

| job | 结果 | 首因 |
| --- | --- | --- |
| `soak (ubuntu-24.04)` | **success** | 短档门＋四枚锚全 `exit=0`，`Long run (>=2h curve)` 真起跑并落账 |
| `soak (windows-2022)` | **failure** | `Fail on broken anchors`：`gate_null`／`anchor_rss`／`anchor_slot`／`anchor_handle` **全 `exit=127`**，原文 `No such file or directory`；`Long run` 步＝`skipped` |
| `soak (macos-latest)` | **failure** | `anchor_fd exit=5`（`caught=false`）；`Long run` 步＝`skipped` |

**缺陷一（Windows）＝产物路径硬编＋`--config` 缺失**。作业里 `cmake --build ... --target soak_probe`
未带 `--config`，而 windows runner 默认 Visual Studio **多配置生成器**会忽略
`-DCMAKE_BUILD_TYPE`，日志实证落点是 `build-soak\Debug\soak_probe.exe`；调用侧硬编
`./build-soak/soak_probe` ⇒ 四个用例从未起跑（127），却被记成「一轮长跑门账」。修法＝
`.github/workflows/soak-nightly.yml` 的 Build 步加 `--config Release`，按 `RUNNER_OS` 分层解析
产物路径（Win＝`build-soak/Release/soak_probe.exe`），**文件不存在即 `exit 1` 并列目录**，路径经
`$GITHUB_ENV` 的 `PROBE` 传给后续四个步（七处调用点全替换）。反向锚＝路径判式若与生成器分层不符，
作业在 Build 步就红，不再伪装成一轮长跑。

**缺陷二（macOS）＝`fd` 通道失真**，机理、探针对照表、修后复测与履历口径影响全部钉在
§2.4.1（该节即为本缺陷而开）。

**本轮未收的账（勿读成已收）**：

1. 修后两处缺陷**尚未推主干**，故 `soak-nightly` 三平台首本「有效账」仍＝**未跑**；需推送后由
   dispatch 或次个自然 cron 重开。
2. Windows `handles` 通道历史仍 0 条（§3 缺口第 1 条口径不变）。
3. 同桶（macos/host）≥5 条修后口径历史仍远未达 `MIN_TREND_SAMPLES=5`，趋势门仍只产告警行。
4. **`perf (windows-2022)` 两本红账（`4c088bd`／`4cc9f0b`）不被本节任何读数覆写**，本页仍不得
   被读成「稳定面全绿」。

## 3. 已知缺口（保留，不回填为通过）

1. **Windows 全平面未验**：`handles` 通道（本次唯一没有取值面的资源通道）在 Win 侧才可读，
   且真机句柄泄漏面此前只在 `leak_probe` 上归因过（见 `docs/perf-gate-history-median.md` 与
   issue #9/#10 的账）。soak 的 Win 长跑账为 0。
2. **Linux／X11 宿主面未编译**：本车道 mac 本机不编译 x11 工具链文件，`soak_probe` 的
   Linux 编译面需一次 CI 或 Debian13 真机才能定性。
3. **`--dialog-native` 未跑**：模态面板阻塞 UI 线程，只允许人工值守档启用，未纳入任何自动账。
4. **null 档长跑无意义**：空后端槽位只增不减，RSS 每轮稳定上浮（实测 20 轮 8432→12368 KiB
   ＝≈200 KiB/轮，`gate-null-20s.log`），长跑判据只认宿主档曲线；null 档定位为「短门＋变异锚」。
5. **7 日连续履历尚未形成**：夜跑一次 dispatch 产物才算一轮履历，且需先确认 schedule 触发在
   本仓库是否真的会跑（§1.3 已给 `total_count=0` 的反例）。
6. **`perf (windows-2022)` 比值门仍红**：属另一条测设缺陷账，本页不得被读成「稳定面全绿」。
7. **libFuzzer 入口不检出逻辑缺陷**：`LLVMFuzzerTestOneInput` 丢弃 `run_once` 返回值（§1.1），
   长跑面实际只覆盖 sanitizer 可见的内存类缺陷。修法（返回值转 `trap`）属 #12 模糊测试半边，
   本车道未改；在该修改落地前，勿把「fuzz 长跑绿」读成「编解码闭环不变量在长跑面也绿」。

## 4. 复跑配方

```bash
# 独立构建目录，避免与其他车道互踩
cmake -S . -B build-soak -DCMAKE_BUILD_TYPE=Release \
      -DFENESTRA_BUILD_TESTS=OFF -DFENESTRA_ENABLE_SOAK=ON
cmake --build build-soak --target soak_probe --parallel

# 短门（数秒级，可与其他任务并行）
./build-soak/soak_probe --platform null --duration 20 --interval 1 --label gate-null
for m in rss slot handle fd zombie; do
  ./build-soak/soak_probe --platform null --duration 20 --interval 1 --anchor "$m"
done

# 长跑（>=2h，独占机器窗口；Windows 无桌面 ⇒ 退 77＝跳过）
./build-soak/soak_probe --platform host --duration 7800 --interval 30 \
    --label $(uname -s)-host-$(date +%Y%m%d) --churn-windows 2 --reload-main \
    > soak.log 2> soak.stderr.log

# 归档＋趋势对比
python3 scripts/soak_history.py --log soak.log --history bench/history/soak.jsonl \
    --platform macos --profile host --commit "$(git rev-parse HEAD)" --summary soak-summary.md
```

长跑必须与任何 ctest／perf／体积读数串行：多会话超订会污染计时与资源曲线
（#25 计时尖峰判例）。归档原始 `.log` 原件入库需 `git add -f`（仓库全局忽略 `*.log`）。
