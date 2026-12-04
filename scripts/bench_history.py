#!/usr/bin/env python3
"""记录并对比性能基准历史。

用法：
    python scripts/bench_history.py --log bench.log \
        --history bench/history/history.jsonl \
        --platform windows --commit "$GITHUB_SHA" \
        [--tolerance 0.30] [--baseline-window 10] [--block-regression] [--summary out.md]

行为：
- 从日志中解析全部 `fns_bench: key=value ...` 结果行，逐指标取中值——
  共享 runner 的单次采样毛刺（观测到 +30%~+90% 漂移）经中值过滤，避免假回归；
- 读取 history JSONL，基线＝同平台最近 N 条（--baseline-window，默认 10）逐指标
  中值，逐项对比（超过 tolerance 标 ⚠️）；
- 追加本次中值结果（带 UTC 时间戳与提交号），打印 Markdown 表，可选写入摘要文件；
- 拦截判据（默认关，需 --block-regression 显式开启）＝asset/ctrl_memcpy 归一化
  比值超历史中值容忍：共享 runner 存在池级整体变慢窗口（观测到 15~18× 基线），
  慢窗等比放大两通道，比值自动豁免；真回归只放大 asset，比值翻红。
  比值有效样本 <5（换代窗口）只告警不拦截；绝对指标回归始终只告警，保留事后分析。
"""

from __future__ import annotations

import argparse
import json
import statistics
import sys
from datetime import datetime, timezone
from pathlib import Path

METRICS = [
    "startup_us",
    "dispatch_ns",
    "wire_ns",
    "asset_ns",
    "config_us",
    "metrics_ns",
    "rss_kb",
    "ctrl_memcpy_ns",
]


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
    result = {
        key: statistics.median(s[key] for s in samples if key in s)
        for key in METRICS
        if any(key in s for s in samples)
    }
    # 比值必须逐行配对后再取中值：asset 与 ctrl 分属不同采样窗口时，各自中值
    # 相除会拼出虚假比值（本机实测单行比值 1.6~3.0 抖动，错配可放大成假回归）。
    ratios = [
        s["asset_ns"] / s["ctrl_memcpy_ns"]
        for s in samples
        if "asset_ns" in s and s.get("ctrl_memcpy_ns", 0) > 0
    ]
    if ratios:
        result["asset_ctrl_ratio"] = statistics.median(ratios)
    return result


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


# 同平台最近 window 条逐指标中值基线（perf-gate-history-median.md §3.1）。
def median_baseline(entries: list[dict], platform: str, window: int) -> dict[str, float]:
    medians: dict[str, float] = {}
    for name in METRICS:
        values = [
            entry["metrics"][name]
            for entry in reversed(entries)
            if entry.get("platform") == platform
            and isinstance(entry.get("metrics"), dict)
            and isinstance(entry["metrics"].get(name), (int, float))
        ][:window]
        if values:
            medians[name] = statistics.median(values)
    return medians


# 归一化比值：优先用写盘时逐行配对的 asset_ctrl_ratio；旧代次条目回退到
# 两通道相除（可能错配，仅作基线近似）。缺任一通道（旧代次二进制/降级轮）返回 None。
def asset_ratio(metrics: dict) -> float | None:
    stored = metrics.get("asset_ctrl_ratio")
    if isinstance(stored, (int, float)) and stored > 0:
        return float(stored)
    asset = metrics.get("asset_ns")
    ctrl = metrics.get("ctrl_memcpy_ns")
    if not isinstance(asset, (int, float)) or not isinstance(ctrl, (int, float)) or ctrl <= 0:
        return None
    return asset / ctrl


MIN_RATIO_SAMPLES = 5


def format_delta(current: float, baseline: float) -> str:
    if baseline == 0:
        return "n/a"
    return f"{(current - baseline) / baseline * 100:+.1f}%"


def render(
    rows: list[tuple[str, float, float | None]],
    platform: str,
    commit: str,
    regressed: set[str],
) -> str:
    lines = [f"### 性能基准（{platform}，commit `{commit[:12]}`）", ""]
    lines.append("| 指标 | 本次 | 基线（窗口中值） | 变化 |")
    lines.append("| --- | ---: | ---: | ---: |")
    for name, current, baseline in rows:
        delta = "n/a" if baseline is None else format_delta(current, baseline)
        if name in regressed:
            delta += " ⚠️"
        if baseline is None:
            lines.append(f"| {name} | {current:.2f} | - | {delta} |")
        else:
            lines.append(f"| {name} | {current:.2f} | {baseline:.2f} | {delta} |")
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
    parser.add_argument(
        "--baseline-window",
        type=int,
        default=10,
        help="基线取同平台最近 N 条逐指标中值（默认 10；有效样本 <5 不拦截）",
    )
    parser.add_argument(
        "--block-regression",
        action="store_true",
        help="开启后 asset/ctrl 归一化比值超容忍即 exit 1（默认关＝legacy 只告警）",
    )
    parser.add_argument("--summary", help="可选：把 Markdown 摘要写入该文件")
    args = parser.parse_args()

    log_text = sys.stdin.read() if args.log == "-" else Path(args.log).read_text(encoding="utf-8")
    metrics = parse_log(log_text)
    history_path = Path(args.history)
    entries = load_history(history_path)
    medians = median_baseline(entries, args.platform, args.baseline_window)

    rows: list[tuple[str, float, float | None]] = []
    regressed: set[str] = set()
    for name in METRICS:
        if name not in metrics:
            continue
        current = metrics[name]
        previous = medians.get(name)
        rows.append((name, current, previous))
        if isinstance(previous, (int, float)) and previous > 0:
            if current > previous * (1.0 + args.tolerance):
                regressed.add(name)

    # 拦截判据＝归一化比值（池级慢窗等比放大分子分母，自动豁免）；绝对项回归
    # 只标 ⚠️ 告警保留事后分析。比值样本不足（换代窗口）不拦截。
    ratio = asset_ratio(metrics)
    ratio_values = [
        r
        for r in (
            asset_ratio(e["metrics"])
            for e in reversed(entries)
            if e.get("platform") == args.platform and isinstance(e.get("metrics"), dict)
        )
        if r is not None
    ][: args.baseline_window]
    ratio_median = statistics.median(ratio_values) if ratio_values else None
    ratio_regressed = (
        ratio is not None
        and ratio_median is not None
        and ratio_median > 0
        and ratio > ratio_median * (1.0 + args.tolerance)
    )
    if ratio is not None:
        rows.append(("asset_over_ctrl", ratio, ratio_median))
        if ratio_regressed:
            regressed.add("asset_over_ctrl")

    entry = {
        "timestamp": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "platform": args.platform,
        "commit": args.commit,
        "metrics": metrics,
    }
    history_path.parent.mkdir(parents=True, exist_ok=True)
    with history_path.open("a", encoding="utf-8") as handle:
        handle.write(json.dumps(entry, ensure_ascii=False, sort_keys=True) + "\n")

    report = render(rows, args.platform, args.commit, regressed)
    print(report)
    if args.summary:
        Path(args.summary).write_text(report, encoding="utf-8")
    if regressed:
        print("bench_history: 检测到性能回归：", file=sys.stderr)
        for name in sorted(regressed):
            print(f"  - {name}", file=sys.stderr)
    if ratio_regressed and args.block_regression:
        if len(ratio_values) < MIN_RATIO_SAMPLES:
            print(
                f"bench_history: 比值回归但样本 {len(ratio_values)} < {MIN_RATIO_SAMPLES}，"
                "只告警不拦截（换代窗口）",
                file=sys.stderr,
            )
            return 0
        print("bench_history: BLOCKED——asset/ctrl 比值超历史中值容忍（真回归形态，"
              "非池级慢窗）", file=sys.stderr)
        return 1
    print("bench_history: 无回归" if not regressed else "bench_history: 回归已记录（不拦截）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
