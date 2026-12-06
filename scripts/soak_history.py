#!/usr/bin/env python3
"""记录并对比 soak 长跑历史（#12 长跑半边的归档与趋势门）。

用法：
    python3 scripts/soak_history.py --log soak-20261206-host.log \
        --history bench/history/soak.jsonl --platform macos --profile host \
        --commit "$GITHUB_SHA" [--tolerance 0.30] [--baseline-window 10] \
        [--block-regression] [--summary out.md]

口径（对齐 scripts/bench_history.py，不另发明一套）：
- 逐指标取本档中值，基线＝同平台同后端最近 N 条的中值，超容差标 ⚠️；
- 曲线通道读不出来就记 NA：NA 通道**不进**指标集，也绝不折算成 0
  （0 会让「无增长」变成假绿，仓库纪律＝断言前先证取值通道非空）；
- 判定本身（阈值／单调段／残留）真源在 examples/soak_probe/verdict.cpp，本脚本
  只做跨夜趋势与归档，因此拦截默认关闭（--block-regression 显式开启）；
- 历史同档样本 < 5 条＝换代窗口，只告警不拦截。
"""

from __future__ import annotations

import argparse
import json
import statistics
import sys
from datetime import datetime, timezone
from pathlib import Path

# 曲线通道（fns_soak: kind=round 行里的字段）。NA 表示本平台无此取值面。
CURVE_METRICS = [
    "rss_kb",
    "fds",
    "threads",
    "handles",
    "children",
    "zombies",
]
# 工作负载证据通道（同一行，但由探针自己维护，恒有值）。
STATE_METRICS = [
    "live_windows",
    "live_webviews",
    "slots",
    "pending",
    "subscribers",
    "invoke_ok",
    "events",
    "churned",
    "subproc",
    "dialog_bad",
]
# 跨夜趋势比较用的通道：绝对量才有「比昨晚高」的意义；累计计数只归档不比较。
# `slots` 曾在此列，实测判例使其退出（2026-12-06，mac-host 260 轮 @60c3880）：Runtime 的
# 槽位向量按设计只增不减，`slots` 中值＝轮次数 × churn_windows（实测 3→521，≈2/轮），
# 与时长成正比而与资源滞留无关——用它做趋势比较会让「跑得更久」恒定判成劣化。
# 真正的槽位泄漏由 `live_windows`／`live_webviews` 承担（净增门限 0，且 kSlot 变异锚实测会红）。
TREND_METRICS = [
    "rss_kb",
    "fds",
    "threads",
    "handles",
    "live_windows",
    "live_webviews",
    "pending",
]
MIN_TREND_SAMPLES = 5
# 可读样本不足一半：该通道任何结论都站不住，记稀疏而非按 0 参与中值。
SPARSE_RATIO = 0.5


def _number(token: str) -> float | None:
    try:
        return float(token)
    except ValueError:
        return None


def parse_log(text: str) -> dict:
    """把一份 soak 日志拆成 meta／曲线样本／结论。"""
    meta: dict = {}
    summary: dict = {}
    rounds: list[dict] = []
    teardown: dict = {}
    for raw in text.splitlines():
        line = raw.strip()
        if line.startswith("fns_soak_meta:"):
            body = line[len("fns_soak_meta:") :]
            for token in body.split():
                if "=" not in token:
                    continue
                key, _, value = token.partition("=")
                if key in ("label", "os", "profile", "started", "mutate", "channels", "na",
                           "planes", "reason"):
                    meta[key] = value
                elif key in ("duration_s", "interval_s", "rounds", "warmup", "min_samples",
                             "rss_limit_kb", "fd_limit", "thread_limit", "handle_limit",
                             "child_limit", "zombie_max", "monotonic", "churn_windows"):
                    number = _number(value)
                    if number is not None:
                        meta[key] = int(number)
                elif key in ("anchor", "churn_load", "reload_main", "notify", "dialog_native"):
                    meta[key] = value == "true"
            continue
        if line.startswith("fns_soak:"):
            body = line[len("fns_soak:") :]
            fields = {}
            for token in body.split():
                if "=" not in token:
                    continue
                key, _, value = token.partition("=")
                fields[key] = value
            kind = fields.get("kind", "round")
            sample = {"round": fields.get("round"), "ui_pumped": fields.get("ui_pumped")}
            for name in CURVE_METRICS + STATE_METRICS:
                if name not in fields:
                    continue
                if fields[name] == "NA":
                    sample[name] = None
                    continue
                number = _number(fields[name])
                sample[name] = number
            if kind == "teardown":
                teardown = sample
            else:
                rounds.append(sample)
            continue
        if line.startswith("fns_soak_summary:"):
            for token in line[len("fns_soak_summary:") :].split():
                if "=" not in token:
                    continue
                key, _, value = token.partition("=")
                summary[key] = value
            continue
    if not rounds:
        raise SystemExit("soak_history: 日志中没有可解析的 fns_soak 曲线行")
    return {"meta": meta, "rounds": rounds, "teardown": teardown, "summary": summary}


def summarize(parsed: dict) -> tuple[dict, list[str], list[str]]:
    """逐通道中值＋末值；NA 通道不产出数值（绝不折算成 0）。"""
    rounds = parsed["rounds"]
    warmup = int(parsed["meta"].get("warmup", 0) or 0)
    post = rounds[warmup:] if len(rounds) > warmup else rounds
    metrics: dict[str, float] = {}
    sparse: list[str] = []
    absent: list[str] = []
    for name in CURVE_METRICS + STATE_METRICS:
        values = [row[name] for row in post if row.get(name) is not None]
        if not values:
            absent.append(name)
            continue
        if len(values) < len(post) * SPARSE_RATIO:
            sparse.append(name)
            continue
        metrics[name] = statistics.median(values)
        metrics[f"{name}_last"] = values[-1]
        metrics[f"{name}_peak"] = max(values)
    return metrics, sparse, absent


def load_history(path: Path) -> list[dict]:
    if not path.exists():
        return []
    entries = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            entries.append(json.loads(line))
        except json.JSONDecodeError:
            continue
    return entries


def same_bucket(entries: list[dict], platform: str, profile: str, window: int) -> list[dict]:
    picked = [
        entry
        for entry in reversed(entries)
        if entry.get("platform") == platform
        and entry.get("profile") == profile
        and isinstance(entry.get("metrics"), dict)
    ]
    return picked[:window]


def median_baseline(bucket: list[dict], name: str) -> float | None:
    values = [
        entry["metrics"][name]
        for entry in bucket
        if isinstance(entry["metrics"].get(name), (int, float))
    ]
    return statistics.median(values) if values else None


def format_delta(current: float, baseline: float) -> str:
    if baseline == 0:
        return "n/a"
    return f"{(current - baseline) / baseline * 100:+.1f}%"


def render(rows, platform: str, profile: str, meta: dict, summary: dict, flagged: set) -> str:
    verdict = summary.get("verdict", "unknown")
    label = meta.get("label", "soak")
    lines = [
        f"### 长跑 soak（{platform}/{profile}，label `{label}`，verdict `{verdict}`）",
        "",
        f"- 时长 {meta.get('duration_s', '?')}s × 间隔 {meta.get('interval_s', '?')}s，"
        f"计划 {meta.get('rounds', '?')} 轮；结论理由：`{summary.get('reasons') or '（无）'}`",
        f"- NA 通道（本平台无取值面，按不可判定处理而非 0）："
        f"`{','.join(meta.get('na', '').split(',')) or '（无）'}`",
        "",
        "| 指标 | 本次中值 | 基线（窗口中值） | 变化 |",
        "| --- | ---: | ---: | ---: |",
    ]
    for name, current, baseline in rows:
        delta = "n/a" if baseline is None else format_delta(current, baseline)
        mark = " ⚠️" if name in flagged else ""
        shown = "-" if baseline is None else f"{baseline:.2f}"
        lines.append(f"| {name} | {current:.2f} | {shown} | {delta}{mark} |")
    lines.append("")
    return "\n".join(lines)


def main() -> int:
    # Windows 控制台默认 CP1252，中文输出会抛 UnicodeEncodeError。
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")

    parser = argparse.ArgumentParser(description="记录并对比 Fenestra soak 长跑历史")
    parser.add_argument("--log", required=True, help="soak_probe 输出日志（- 表示 stdin）")
    parser.add_argument("--history", required=True, help="JSONL 历史文件")
    parser.add_argument("--platform", required=True, help="平台标识：macos / windows / linux")
    parser.add_argument("--profile", default="host", help="后端档位：host / null")
    parser.add_argument("--commit", default="local", help="提交号或版本标识")
    parser.add_argument("--tolerance", type=float, default=0.30, help="允许的劣化比例（默认 0.30）")
    parser.add_argument("--baseline-window", type=int, default=10, help="基线取最近 N 条（默认 10）")
    parser.add_argument(
        "--block-regression",
        action="store_true",
        help="开启后趋势劣化即 exit 1（默认关＝只归档与告警，判定门在探针自身退出码）",
    )
    parser.add_argument("--summary", help="可选：把 Markdown 摘要写入该文件")
    args = parser.parse_args()

    text = sys.stdin.read() if args.log == "-" else Path(args.log).read_text(encoding="utf-8")
    parsed = parse_log(text)
    metrics, sparse, absent = summarize(parsed)
    meta = parsed["meta"]
    summary = parsed["summary"]
    verdict = summary.get("verdict", "unknown")
    # 不可判定绝不写绿：归档照做，但拦截判定与告警都要如实带上原因。
    undecidable = verdict in ("undecidable", "no_desktop", "start_failed") or not post_ok(summary)

    history_path = Path(args.history)
    entries = load_history(history_path)
    bucket = same_bucket(entries, args.platform, args.profile, args.baseline_window)

    rows = []
    flagged = set()
    for name in TREND_METRICS:
        if name not in metrics:
            continue
        baseline = median_baseline(bucket, name)
        rows.append((name, metrics[name], baseline))
        if baseline is not None and baseline > 0 and metrics[name] > baseline * (1.0 + args.tolerance):
            flagged.add(name)

    entry = {
        "timestamp": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "platform": args.platform,
        "profile": args.profile,
        "commit": args.commit,
        "label": meta.get("label", "soak"),
        "duration_s": meta.get("duration_s"),
        "interval_s": meta.get("interval_s"),
        "rounds": len(parsed["rounds"]),
        "verdict": verdict,
        "reasons": summary.get("reasons", ""),
        "notes": summary.get("notes", ""),
        "na_channels": meta.get("na", ""),
        "sparse_channels": ",".join(sparse),
        "absent_channels": ",".join(absent),
        "metrics": metrics,
    }
    history_path.parent.mkdir(parents=True, exist_ok=True)
    with history_path.open("a", encoding="utf-8") as handle:
        handle.write(json.dumps(entry, ensure_ascii=False, sort_keys=True) + "\n")

    report = render(rows, args.platform, args.profile, meta, summary, flagged)
    print(report)
    if args.summary:
        Path(args.summary).write_text(report, encoding="utf-8")

    if sparse:
        print(f"soak_history: 通道读数稀疏（<50% 样本可取）：{', '.join(sparse)}", file=sys.stderr)
    if absent:
        print(f"soak_history: 通道无取值面（NA，不参与比较）：{', '.join(absent)}", file=sys.stderr)
    if undecidable:
        print(
            f"soak_history: 本轮结论为 {verdict}＝不可判定，不计入趋势拦截"
            f"（理由：{summary.get('reasons', 'n/a')}）",
            file=sys.stderr,
        )
    if flagged:
        print("soak_history: 趋势劣化：" + ", ".join(sorted(flagged)), file=sys.stderr)

    # 门分两层：探针自身判定 fail＝硬红（真源在 verdict.cpp，趋势不参与投票）；
    # 跨夜趋势劣化＝软信号，需同档历史 >= MIN_TREND_SAMPLES 才允许拦截。
    harness_fail = verdict == "fail"
    if harness_fail:
        print(f"soak_history: 探针判定 fail：{summary.get('reasons', 'n/a')}", file=sys.stderr)
    if args.block_regression and harness_fail:
        print("soak_history: BLOCKED——长跑判定为 fail", file=sys.stderr)
        return 1
    if args.block_regression and flagged:
        if undecidable:
            print("soak_history: 趋势劣化但本轮不可判定，只告警不拦截", file=sys.stderr)
            return 0
        usable = sum(1 for e in bucket if isinstance(e["metrics"].get("rss_kb"), (int, float)))
        if usable < MIN_TREND_SAMPLES:
            print(
                f"soak_history: 趋势劣化但同档历史仅 {usable} 条 < {MIN_TREND_SAMPLES}，"
                "只告警不拦截（换代窗口）",
                file=sys.stderr,
            )
            return 0
        print("soak_history: BLOCKED——soak 趋势超容忍", file=sys.stderr)
        return 1
    print("soak_history: 已归档" + ("" if not flagged and not harness_fail else "（已记录，不拦截）"))
    return 0


def post_ok(summary: dict) -> bool:
    """summary 行的 decidable 字段：缺字段也算不可判定。"""
    return summary.get("decidable", "false") == "true"


if __name__ == "__main__":
    sys.exit(main())
