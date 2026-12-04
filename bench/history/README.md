# 性能基准历史

`history.jsonl` 每行一条基准结果：

```json
{"timestamp":"2026-12-01T12:00:00+00:00","platform":"windows","commit":"abc123","metrics":{"startup_us":12.3,"asset_ns":1500.0,"ctrl_memcpy_ns":1200.0,"asset_ctrl_ratio":1.25}}
```

`asset_ctrl_ratio` 为逐行配对（每轮 `fns_bench` 输出内 asset/ctrl 相除后取中值）的归一化比值；早期条目可能缺 `ctrl_memcpy_ns` / `asset_ctrl_ratio`（对照通道上线前的代次），对比时自动回退或豁免。

记录与对比由 `scripts/bench_history.py` 完成，CI 的 `perf` 任务会：

1. 从 `bench-history` 分支恢复历史（存在时）；
2. 运行 `fns_bench`（`FNS_BENCH_BUDGET=off`，绝对预算超阈仅告警）并解析 `fns_bench: ...` 输出；
3. 与同平台最近 `--baseline-window`（默认 10）条逐指标中值对比，超过 `--tolerance`（默认 30%）标 ⚠️（仅告警）；
4. 拦截判据＝写盘时逐行配对的 `asset_ctrl_ratio`（asset/对照 memcpy 比值）超历史中值 ×(1+tolerance)，需 `--block-regression`（CI 已开启）；比值有效样本 <5 或旧代次条目缺对照通道时自动降级为仅告警；
5. 追加本次结果并作为 artifact 上传，`bench-history` 任务汇总后推回专用分支。

判据设计与慢窗实证（hosted runner 池级变慢实测 15~18× 基线）见 `docs/perf-gate-history-median.md`。

本地复现：

```powershell
build-verify\Release\fns_bench.exe | Tee-Object bench.log
python scripts\bench_history.py --log bench.log --history bench\history\history.jsonl `
  --platform windows --commit local --tolerance 0.30
```

历史文件按平台分组，避免不同机器的绝对值互相污染；跨平台只对比趋势，不做绝对阈值。
