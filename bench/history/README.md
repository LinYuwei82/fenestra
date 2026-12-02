# 性能基准历史

`history.jsonl` 每行一条基准结果：

```json
{"timestamp":"2026-12-01T12:00:00+00:00","platform":"windows","commit":"abc123","metrics":{"startup_us":12.3,"dispatch_ns":45.6}}
```

记录与对比由 `scripts/bench_history.py` 完成，CI 的 `perf` 任务会：

1. 从 `bench-history` 分支恢复历史（存在时）；
2. 运行 `fns_bench` 并解析 `fns_bench: ...` 输出；
3. 与同平台最近一条对比，超过 `--tolerance`（默认 30%）标记为回归并输出 ⚠️ 摘要（仅告警，不使任务失败）；
4. 追加本次结果并作为 artifact 上传，`bench-history` 任务汇总后推回专用分支。

本地复现：

```powershell
build-verify\Release\fns_bench.exe | Tee-Object bench.log
python scripts\bench_history.py --log bench.log --history bench\history\history.jsonl `
  --platform windows --commit local --tolerance 0.30
```

历史文件按平台分组，避免不同机器的绝对值互相污染；跨平台只对比趋势，不做绝对阈值。
