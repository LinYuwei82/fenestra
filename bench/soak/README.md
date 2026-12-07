# soak 长跑历史（#12 长跑半边）

`soak.jsonl` 每行一条长跑归档，由 `scripts/soak_history.py` 从 `soak_probe` 的
stdout 解析后追加：

```json
{"timestamp":"2026-12-06T04:57:53+00:00","platform":"macos","profile":"host",
 "commit":"4c088bd","label":"host-check","duration_s":90,"interval_s":5,"rounds":18,
 "verdict":"pass","reasons":"","notes":"channel_na_expected:handles=no-win32-handle-table",
 "na_channels":"handles=no-win32-handle-table","sparse_channels":"","absent_channels":"handles",
 "metrics":{"rss_kb":86304.0,"rss_kb_last":87120.0,"rss_kb_peak":87120.0,"fds":45.0, ...}}
```

字段口径：

| 字段 | 含义 |
| --- | --- |
| `platform` / `profile` | 平台标识与后端档位（`host`＝真平台后端＋真窗口；`null`＝无显示依赖档）。两者分桶，绝不相混：null 后端槽位只增不减，指标量级与 host 无可比性 |
| `verdict` | 探针自身结论：`pass` / `fail` / `undecidable` / `no_desktop` / `start_failed`。判定真源在 `examples/soak_probe/verdict.cpp`，本目录只归档不复算 |
| `reasons` / `notes` | 红因与备注（原样透传，含 `channel_na_expected:*`、`live_webview_channel_undecidable:*`） |
| `na_channels` | 本平台**本就没有取值面**的通道及原因（NA ≠ 0：读不出来的通道不进指标集，也绝不折算成 0） |
| `sparse_channels` | 可读样本不足一半的通道：结论一律「不可判定」 |
| `metrics` | 逐通道中值＋`*_last`＋`*_peak`（暖机样本与 `kind=teardown` 行都不进曲线） |
| `metrics.rss_kb` | **macOS 侧口径分界（2026-12-06）**：本笔根修前取 `task_basic_info.resident_size`，之后取 `task_vm_info.phys_footprint`（含压缩＋换出量，与 Instruments／活动监视器同口径）。两者跨口径不可直接比大小，故分界前后的行属不同基线族——趋势门本身按「同桶最近 N 条」取中值，遇到分界只会进换代告警，不会据此拦截。**分界的物理方向**：`phys_footprint` 不计**干净 file-backed 驻留页**（只读映射触发后 `resident_size` +65552 KiB 而 `phys_footprint` 仅 +32 KiB；脏匿名页则两者同增，实测件 `docs/evidence/fns-soak-20261206/rss-caliber-probe.md`），故宿主档修后读数**低于**修前属正常，不得读成内存改善。**已入账样本**：修前 macos/host 2 条（短档 86304／长跑 53368）＋修后 1 条（28849，label `mac-host-rerun-20261206`）；因此对第 4 行算出的 `基线 69836 → -58.7%` 是跨口径合成的数字，**无物理含义**，只在换代告警层面出现 |

| `metrics.fds` | **macOS 侧口径分界（2026-12-08）**：本笔根修前用 `proc_pidinfo(PROC_PIDLISTFDS, 0, nullptr, 0)` 的返回值换算描述符数，该调用在 mac 上**不给真实需求量**而给**按 fd 表容量分档**的值⇒修前的 mac 行 `fds`／`fds_last`／`fds_peak` 是常量档位（现存 4 条 mac 行全为 `45.0`），其「fd 稳定」只等于「采样窗内未跨容量档」，不等于无 fd 泄漏；修后＝`count_fds_mac()` 传真缓冲并按返回量扩容，是在用描述符真读数（机理与探针对照表见 `docs/stability.md` §2.4.1）。跨口径不可比，故修后 mac 的 fd 曲线自下一轮长跑起重开，旧行只留原读数不改写。**Linux／Windows 不受影响**：Linux 走 `/proc/self/fd` 真目录计数，Windows 该通道本就 NA（`no-posix-fd-table`） |

## 记录与对比

```bash
# 长跑（判据要求 >=2h；宿主档需独占机器时段，与 ctest／perf／体积读数串行）
./build-soak/soak_probe --platform host --duration 7800 --interval 30 \
    --label mac-host-$(date +%Y%m%d) --churn-windows 2 --reload-main \
    > soak.log 2> soak.stderr.log

# 归档＋趋势对比（默认不拦截，判定门在探针退出码）
python3 scripts/soak_history.py --log soak.log --history bench/history/soak.jsonl \
    --platform macos --profile host --commit "$(git rev-parse HEAD)" \
    --summary soak-summary.md
```

拦截分层（与 `bench/history/README.md` 的 perf 门同思路，不另发明一套）：

1. **硬门＝探针退出码**：`0` 通过／`2` 超阈值／`3` 不可判定／`4` 起不来／
   `5` 变异锚未抓住／`64` 用法错误／`77` 宿主后端无桌面会话（跳过≠通过）。
2. **趋势门＝`soak_history.py`**：同平台同后端最近 `--baseline-window`（默认 10）条
   中值对比，超 `--tolerance`（默认 30%）标 ⚠️；只有显式 `--block-regression` 才拦截，
   且同档历史 <5 条（换代窗口）自动降级为仅告警；`verdict` 不可判定的轮次
   一律不参与趋势拦截（数字本身不可信）。
3. nightly（`.github/workflows/soak-nightly.yml`）不含任何 publish／部署步骤，
   归档只进 Actions 工件与 `bench/history/soak.jsonl` 副本，不回写主干。

## 变异锚（证明阈值判定不是恒绿）

```bash
./build-soak/soak_probe --platform null --duration 20 --interval 1 --anchor rss
./build-soak/soak_probe --platform null --duration 20 --interval 1 --anchor fd      # POSIX
./build-soak/soak_probe --platform null --duration 20 --interval 1 --anchor handle  # Win 句柄／POSIX 线程
./build-soak/soak_probe --platform null --duration 20 --interval 1 --anchor slot
./build-soak/soak_probe --platform null --duration 20 --interval 1 --anchor zombie  # 需 FNS_SOAK_DEBUG_ZOMBIE
```

每枚锚的判据四条：刀落上（`fns_soak_anchor: caught=true`）、红因落在点名通道
（`fns_soak_summary: reasons=` 里必须是该通道名）、本平台造不出时退 3 记「不可判定」
（绝不写「锚通过」）、还原后短档回绿。首次实测账见
[docs/evidence/fns-soak-20261206/](../evidence/fns-soak-20261206/README.md)。
