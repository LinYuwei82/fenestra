#!/usr/bin/env python3
"""bench_history.py 历史中值/比值拦截判据的单元测试（stdlib unittest，无 pytest 依赖）。

判据契约见 docs/perf-gate-history-median.md §3：
- 拦截只看 asset/ctrl 归一化比值，绝对指标回归只告警；
- 池级等比慢窗（两通道同倍放大）必须豁免；
- 比值有效样本 <5 或旧代次二进制缺 ctrl 通道时不得拦截；
- 默认（legacy）不拦截，--block-regression 显式开启。
"""

from __future__ import annotations

import json
import statistics
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent / "bench_history.py"
sys.path.insert(0, str(SCRIPT.parent))
import bench_history as bh  # noqa: E402

PLATFORM = "windows"


def entry(asset: float, ctrl: float, **extra: float) -> dict:
    metrics = {"asset_ns": asset, "ctrl_memcpy_ns": ctrl, **extra}
    return {"platform": PLATFORM, "commit": "hist", "metrics": metrics}


def write_history(path: Path, entries: list[dict]) -> None:
    path.write_text(
        "".join(json.dumps(e, ensure_ascii=False) + "\n" for e in entries), encoding="utf-8"
    )


def write_log(path: Path, asset: float, ctrl: float, with_ctrl: bool = True) -> None:
    line = f"fns_bench: startup_us=100.0 dispatch_ns=10.0 wire_ns=100.0 asset_ns={asset}"
    if with_ctrl:
        line += f" ctrl_memcpy_ns={ctrl}"
    path.write_text(line + "\n", encoding="utf-8")


def run_script(history: Path, log: Path, *args: str) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, str(SCRIPT), "--log", str(log), "--history", str(history),
         "--platform", PLATFORM, "--commit", "test", *args],
        capture_output=True,
        text=True,
    )


class BenchHistoryGateTest(unittest.TestCase):
    def _run(self, entries: list[dict], asset: float, ctrl: float, *args: str,
             with_ctrl: bool = True) -> subprocess.CompletedProcess:
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "history.jsonl"
            log = Path(tmp) / "bench.log"
            write_history(history, entries)
            write_log(log, asset, ctrl, with_ctrl=with_ctrl)
            return run_script(history, log, *args)

    def test_median_baseline_robust_to_outlier(self) -> None:
        # 10 条健康基线里混 1 条 15× 污染值：中值判据不应被单点带偏。
        entries = [entry(1500, 12000) for _ in range(9)] + [entry(22500, 180000)]
        proc = self._run(entries, 1550, 12100, "--block-regression")
        self.assertEqual(proc.returncode, 0, proc.stderr)

    def test_ratio_red_blocks_with_enough_samples(self) -> None:
        # 比值真回归形态：asset 单独 +60%，ctrl 不变，样本充足。
        entries = [entry(1500, 12000) for _ in range(8)]
        proc = self._run(entries, 2400, 12000, "--block-regression")
        self.assertEqual(proc.returncode, 1, proc.stderr)
        self.assertIn("BLOCKED", proc.stderr)

    def test_equal_slow_env_exempts_ratio(self) -> None:
        # 池级慢窗反证：两通道同倍 15× 放大，绝对项全红但比值不变 ⇒ 放行。
        entries = [entry(1500, 12000) for _ in range(8)]
        proc = self._run(entries, 22500, 180000, "--block-regression")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("检测到性能回归", proc.stderr)  # 绝对项仍告警

    def test_few_ratio_samples_warn_only(self) -> None:
        # 换代窗口：比值样本 4 < 5，即使比值红也只告警。
        entries = [entry(1500, 12000) for _ in range(4)]
        proc = self._run(entries, 2400, 12000, "--block-regression")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("只告警不拦截", proc.stderr)

    def test_legacy_default_never_blocks(self) -> None:
        # 默认（无 --block-regression）＝legacy：比值红也 exit 0。
        entries = [entry(1500, 12000) for _ in range(8)]
        proc = self._run(entries, 2400, 12000)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("asset_over_ctrl", proc.stderr)  # 比值回归仍被标出，只是不拦截

    def test_missing_ctrl_channel_warn_only(self) -> None:
        # 旧代次二进制无 ctrl 字段：比值判据不可用 ⇒ 不拦截。
        entries = [entry(1500, 12000) for _ in range(8)]
        proc = self._run(entries, 2400, 12000, "--block-regression",
                          with_ctrl=False)
        self.assertEqual(proc.returncode, 0, proc.stderr)

    def test_history_appended(self) -> None:
        entries = [entry(1500, 12000) for _ in range(8)]
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "history.jsonl"
            log = Path(tmp) / "bench.log"
            write_history(history, entries)
            write_log(log, 1550, 12100)
            proc = run_script(history, log)
            self.assertEqual(proc.returncode, 0, proc.stderr)
            lines = history.read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(lines), 9)
            added = json.loads(lines[-1])
            self.assertEqual(added["metrics"]["asset_ns"], 1550.0)
            self.assertIn("timestamp", added)

    def test_parse_log_paired_ratio(self) -> None:
        # 逐行配对：比值中值取自各行 asset/ctrl，而非两指标各自中值相除。
        text = (
            "fns_bench: asset_ns=1200 ctrl_memcpy_ns=1000\n"
            "fns_bench: asset_ns=1300 ctrl_memcpy_ns=900\n"
            "fns_bench: asset_ns=5000 ctrl_memcpy_ns=4000\n"
        )
        metrics = bh.parse_log(text)
        expected = statistics.median([1.2, 1300 / 900, 1.25])
        self.assertAlmostEqual(metrics["asset_ctrl_ratio"], expected)
        # 错配口径（各自中值相除）会得到不同值，判据必须优先配对结果。
        self.assertNotAlmostEqual(metrics["asset_ns"] / metrics["ctrl_memcpy_ns"], expected)
        # 写盘条目携带配对比值，供后续轮次作基线。
        entries = [dict(entry(1500, 12000), metrics={"asset_ns": 1500, "ctrl_memcpy_ns": 12000,
                                                     "asset_ctrl_ratio": 1.25}) for _ in range(8)]
        proc = self._run(entries, 1560, 1250, "--block-regression")
        self.assertEqual(proc.returncode, 0, proc.stderr)


if __name__ == "__main__":
    unittest.main()
