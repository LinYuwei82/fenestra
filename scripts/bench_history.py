#!/usr/bin/env python3
"""记录并对比性能基准历史。

用法：
    python scripts/bench_history.py --log bench.log \
        --history bench/history/history.jsonl \
        --platform windows --commit "$GITHUB_SHA" [--tolerance 0.30] [--summary out.md]

行为：
- 从日志中解析全部 `fns_bench: key=value ...` 结果行，逐指标取中值——
  共享 runner 的单次采样毛刺（观测到 +30%~+90% 漂移）经中值过滤，避免假回归；
- 读取 history JSONL，取同平台最近一条作为基线，逐项对比（超过 tolerance 视为回归）；
- 追加本次中值结果（带 UTC 时间戳与提交号），打印 Markdown 表，可选写入摘要文件；
- 存在回归时返回 1（仍先追加记录，便于事后分析）。
"""

from __future__ import annotations

import argparse
import json
import statistics
import sys
from datetime import datetime, timezone
from pathlib import Path

METRICS = ["startup_us", "dispatch_ns", "wire_ns", "asset_ns", "config_us", "metrics_ns", "rss_kb"]


def parse_log(text: str) -> dict[str, float]:
    samples: list[dict[str, float]] = []
    for line in text.splitlines():
        line = line.strip()
        if not line.startswith("fns_bench:"):
            continue
        metrics: dict[str, float] = {}
        for token in line[len("fns_bench:") :].split():
            if "=" not in token:
                continue
            key, _, value = token.partition("=")
            if key not in METRICS:
                continue
            try:
                metrics[key] = float(value)
            except ValueError:
                continue
        if metrics:
            samples.append(metrics)
    if not samples:
        raise SystemExit("bench_history: 日志中没有可解析的 fns_bench 结果行")
    # 每个指标独立取中值：某轮缺个别指标不影响其余指标的稳定性。
    return {
        key: statistics.median(s[key] for s in samples if key in s)
        for key in METRICS
        if any(key in s for s in samples)
    }


def load_history(path: Path) -> list[dict]:
    if not path.exists():
        return []
    entries: list[dict] = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            entries.append(json.loads(line))
        except json.JSONDecodeError:
            continue
    return entries


def find_baseline(entries: list[dict], platform: str) -> dict | None:
    for entry in reversed(entries):
        if entry.get("platform") == platform and isinstance(entry.get("metrics"), dict):
            return entry
    return None


def format_delta(current: float, baseline: float) -> str:
    if baseline == 0:
        return "n/a"
    return f"{(current - baseline) / baseline * 100:+.1f}%"


def render(rows: list[tuple[str, float, float | None]], platform: str, commit: str) -> str:
    lines = [f"### 性能基准（{platform}，commit `{commit[:12]}`）", ""]
    lines.append("| 指标 | 本次 | 基线 | 变化 |")
    lines.append("| --- | ---: | ---: | ---: |")
    for name, current, baseline in rows:
        if baseline is None:
            lines.append(f"| {name} | {current:.2f} | - | - |")
        else:
            lines.append(f"| {name} | {current:.2f} | {baseline:.2f} | {format_delta(current, baseline)} |")
    lines.append("")
    return "\n".join(lines)


def main() -> int:
    # Windows CI 的控制台默认使用 CP1252，直接打印中文会抛 UnicodeEncodeError。
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description="记录并对比 Fenestra 性能基准历史")
    parser.add_argument("--log", required=True, help="fns_bench 输出日志")
    parser.add_argument("--history", required=True, help="JSONL 历史文件")
    parser.add_argument("--platform", required=True, help="平台标识，如 windows / ubuntu-24.04")
    parser.add_argument("--commit", default="local", help="提交号或版本标识")
    parser.add_argument("--tolerance", type=float, default=0.30, help="允许的回归比例（默认 0.30）")
    parser.add_argument("--summary", help="可选：把 Markdown 摘要写入该文件")
    args = parser.parse_args()

    log_text = sys.stdin.read() if args.log == "-" else Path(args.log).read_text(encoding="utf-8")
    metrics = parse_log(log_text)
    history_path = Path(args.history)
    entries = load_history(history_path)
    baseline = find_baseline(entries, args.platform)

    rows: list[tuple[str, float, float | None]] = []
    regressions: list[str] = []
    for name in METRICS:
        if name not in metrics:
            continue
        current = metrics[name]
        previous = baseline["metrics"].get(name) if baseline else None
        rows.append((name, current, previous))
        if isinstance(previous, (int, float)) and previous > 0:
            if current > previous * (1.0 + args.tolerance):
                regressions.append(f"{name}: {previous:.2f} -> {current:.2f}")

    entry = {
        "timestamp": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "platform": args.platform,
        "commit": args.commit,
        "metrics": metrics,
    }
    history_path.parent.mkdir(parents=True, exist_ok=True)
    with history_path.open("a", encoding="utf-8") as handle:
        handle.write(json.dumps(entry, ensure_ascii=False, sort_keys=True) + "\n")

    report = render(rows, args.platform, args.commit)
    print(report)
    if args.summary:
        Path(args.summary).write_text(report, encoding="utf-8")
    if regressions:
        print("bench_history: 检测到性能回归：", file=sys.stderr)
        for item in regressions:
            print(f"  - {item}", file=sys.stderr)
        return 1
    print("bench_history: 无回归")
    return 0


if __name__ == "__main__":
    sys.exit(main())
