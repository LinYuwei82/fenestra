#!/usr/bin/env python3
"""从 soak_probe 的 stdout 日志复算 §2.5 形状的曲线判据（暖机 6 样本后窗口）。
口径真源：examples/soak_probe/verdict.h（暖机 6／样本下限 12／每步容差 64 KiB 只作用于 RSS）。"""
import re
import statistics
import sys

WARMUP = 6
RSS_EPS_KB = 64
KEYS = ("rss_kb", "fds", "threads", "live_windows", "live_webviews",
        "pending", "subscribers", "children", "zombies")
LINE = re.compile(r"^fns_soak: kind=round\b.*$")


def parse(path):
    rows = []
    with open(path, encoding="utf-8", errors="replace") as fh:
        for ln in fh:
            if not LINE.match(ln):
                continue
            kv = dict(t.split("=", 1) for t in ln.split() if "=" in t)
            if kv.get("round") is None:
                continue
            rows.append({k: kv.get(k) for k in KEYS} | {"round": int(kv["round"]),
                                                        "counters": kv.get("invoke_ok"),
                                                        "raw": kv})
    return rows


def num(val):
    return None if val in (None, "NA") else float(val)


def longest_strict_rise(seq, eps):
    best = run = 0
    for prev, cur in zip(seq, seq[1:]):
        if cur > prev + eps:
            run += 1
            best = max(best, run)
        else:
            run = 0
    return best


def main(path):
    rows = parse(path)
    if not rows:
        print("no round lines")
        return 1
    tail = [r for r in rows if r["round"] >= WARMUP]
    print(f"round_lines={len(rows)} last_round={rows[-1]['round']} post_warmup={len(tail)}")
    for key in KEYS:
        vals = [num(r[key]) for r in tail]
        vals = [v for v in vals if v is not None]
        if not vals:
            print(f"{key}: NA(全部不可读)")
            continue
        eps = RSS_EPS_KB if key == "rss_kb" else 0
        print(f"{key}: first={vals[0]:g} last={vals[-1]:g} min={min(vals):g} "
              f"median={statistics.median(vals):g} max={max(vals):g} "
              f"distinct={len(set(vals))} longest_rise={longest_strict_rise(vals, eps)}")
    last = rows[-1]["raw"]
    print("final_counters: " + " ".join(f"{k}={last.get(k)}" for k in
          ("invoke_ok", "events", "churned", "subproc", "frames", "dialog_bad", "ui_pumped")))
    for key in ("children", "zombies", "pending", "subscribers", "dialog_bad"):
        vals = {r["raw"].get(key) for r in rows}
        print(f"residue_{key}: values={sorted(vals)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
