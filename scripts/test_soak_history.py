#!/usr/bin/env python3
"""soak_history.py 归档与趋势门单元测试（stdlib unittest，无 pytest 依赖）。

判据契约（docs/stability.md §归档与门）：
- NA 通道绝不折算成 0：读不出来的通道不得出现在指标集里，否则「无增长」变假绿；
- 判定本身（阈值／单调段／残留）真源在探针，历史门只做趋势，默认不拦截；
- 同档历史 < 5 条＝换代窗口，只告警不拦截；
- 探针结论为 undecidable／no_desktop 时，归档照做但趋势门必须点名「不可判定」。
"""

from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent / "soak_history.py"
sys.path.insert(0, str(SCRIPT.parent))
import soak_history as sh  # noqa: E402

PLATFORM = "macos"
PROFILE = "host"

META = (
    "fns_soak_meta: label=t os=macos profile=host started=2026-12-06T00:00:00Z "
    "duration_s=20 interval_s=1 rounds=20 mutate=none anchor=false "
    "channels=rss,fds,threads,children na=handles=no-win32-handle-table warmup=2 "
    "min_samples=12\n"
)


def curve(t_ms: int, round_: int, rss: float, handles: str = "NA", live: int = 1,
          slots: int = 3) -> str:
    return (
        f"fns_soak: kind=round label=t t_ms={t_ms} round={round_} rss_kb={rss} fds=45 "
        f"threads=7 handles={handles} children=0 zombies=0 live_windows={live} "
        f"live_webviews={live} slots={slots} pending=0 subscribers=0 invoke_ok=2 events=8 "
        f"churned=2 subproc=1 dialog_bad=0 frames=4 ui_pumped=true\n"
    )


def summary(verdict: str, decidable: str = "true", reasons: str = "") -> str:
    return (
        f"fns_soak_summary: label=t verdict={verdict} decidable={decidable} rounds=20 "
        f"reasons={reasons} notes=\n"
    )


def write_log(path: Path, text: str) -> None:
    path.write_text(text, encoding="utf-8")


def run_script(history: Path, log: Path, *args: str) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, str(SCRIPT), "--log", str(log), "--history", str(history),
         "--platform", PLATFORM, "--profile", PROFILE, "--commit", "test", *args],
        capture_output=True,
        text=True,
    )


def history_entry(rss: float) -> dict:
    return {
        "platform": PLATFORM,
        "profile": PROFILE,
        "commit": "hist",
        "verdict": "pass",
        "metrics": {"rss_kb": rss, "fds": 45.0, "threads": 7.0, "live_windows": 1.0},
    }


def write_history(path: Path, entries: list[dict]) -> None:
    path.write_text("".join(json.dumps(e, ensure_ascii=False) + "\n" for e in entries),
                    encoding="utf-8")


class SoakHistoryTest(unittest.TestCase):
    def test_na_channel_never_becomes_zero(self) -> None:
        # 全 NA 的通道必须缺席，不得以 0 参与中值（假绿防线）。
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 1000 + i) for i in range(6))
                      + summary("pass"))
            parsed = sh.parse_log(log.read_text(encoding="utf-8"))
            metrics, _sparse, absent = sh.summarize(parsed)
            self.assertIn("handles", absent)
            self.assertNotIn("handles", metrics)
            self.assertNotIn("handles_last", metrics)

    def test_median_robust_to_single_spike(self) -> None:
        values = [1000, 1000, 90000, 1002, 1001, 1000]
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, values[i]) for i in range(6))
                      + summary("pass"))
            metrics, _sparse, _absent = sh.summarize(sh.parse_log(
                log.read_text(encoding="utf-8")))
            self.assertLess(metrics["rss_kb"], 2000)

    def test_warmup_and_teardown_excluded(self) -> None:
        # 暖机 2 条：前两条 99999 不得进中值；teardown 行不得进曲线。
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "soak.log"
            text = META + "".join(curve(i * 1000, i, 99999 if i < 2 else 1000) for i in range(6))
            text += "fns_soak: kind=teardown label=t t_ms=6000 round=-1 rss_kb=1 fds=1 " \
                    "threads=1 handles=NA children=0 zombies=0 live_windows=0 " \
                    "live_webviews=0 slots=6 pending=0 subscribers=0 invoke_ok=0 events=0 " \
                    "churned=0 subproc=0 dialog_bad=0 frames=0 ui_pumped=true\n"
            write_log(log, text + summary("pass"))
            parsed = sh.parse_log(log.read_text(encoding="utf-8"))
            self.assertEqual(len(parsed["rounds"]), 6)
            self.assertIn("rss_kb", parsed["teardown"])
            metrics, _sparse, _absent = sh.summarize(parsed)
            self.assertLess(metrics["rss_kb"], 2000)

    def test_undecidable_recorded_and_reported(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 1000) for i in range(6))
                      + summary("undecidable", decidable="false",
                                reasons="insufficient_samples=4"))
            done = run_script(history, log)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn("不可判定", done.stderr)
            entry = json.loads(history.read_text(encoding="utf-8").splitlines()[-1])
            self.assertEqual(entry["verdict"], "undecidable")
            self.assertIn("insufficient_samples", entry["reasons"])

    def test_legacy_default_does_not_block(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            write_history(history, [history_entry(1000) for _ in range(6)])
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 5000) for i in range(6))
                      + summary("pass"))
            done = run_script(history, log)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn("⚠️", done.stdout)
            self.assertIn("趋势劣化", done.stderr)
            self.assertIn("不拦截", done.stdout + done.stderr)

    def test_block_with_enough_history(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            write_history(history, [history_entry(1000) for _ in range(6)])
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 5000) for i in range(6))
                      + summary("pass"))
            done = run_script(history, log, "--block-regression")
            self.assertEqual(done.returncode, 1, done.stderr)
            self.assertIn("BLOCKED", done.stderr)

    def test_few_history_samples_warn_only(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            write_history(history, [history_entry(1000) for _ in range(2)])
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 5000) for i in range(6))
                      + summary("pass"))
            done = run_script(history, log, "--block-regression")
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn("换代窗口", done.stderr)

    def test_harness_fail_is_hard_red(self) -> None:
        # 探针自身判定 fail＝硬红，与趋势无关（趋势甚至没有历史可比）。
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 1000) for i in range(6))
                      + summary("fail", reasons="rss_growth=99999>24576"))
            default = run_script(history, log)
            self.assertEqual(default.returncode, 0, default.stderr)
            self.assertIn("探针判定 fail", default.stderr)
            blocked = run_script(history, log, "--block-regression")
            self.assertEqual(blocked.returncode, 1, blocked.stderr)
            self.assertIn("BLOCKED", blocked.stderr)
            self.assertIn("rss_growth", json.loads(
                history.read_text(encoding="utf-8").splitlines()[-1])["reasons"])

    def test_undecidable_never_blocks_on_trend(self) -> None:
        # 不可判定轮的曲线数字不可信：趋势再差也只能告警（绝不把 NA/不足样本当证据）。
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            write_history(history, [history_entry(1000) for _ in range(6)])
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 5000) for i in range(6))
                      + summary("undecidable", decidable="false",
                                reasons="no_ui_pump"))
            done = run_script(history, log, "--block-regression")
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn("不可判定", done.stderr)
            self.assertNotIn("BLOCKED", done.stderr)

    def test_history_appended_once_per_run(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 1000) for i in range(6))
                      + summary("pass"))
            first = run_script(history, log)
            self.assertEqual(first.returncode, 0, first.stderr)
            second = run_script(history, log)
            self.assertEqual(second.returncode, 0, second.stderr)
            self.assertEqual(len(history.read_text(encoding="utf-8").splitlines()), 2)

    def test_profile_buckets_do_not_mix(self) -> None:
        # null 档基线绝不能拿来判 host 档的劣化（后端语义不同）。
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            write_history(history, [{"platform": PLATFORM, "profile": "null", "commit": "h",
                                     "verdict": "pass", "metrics": {"rss_kb": 1000.0}}
                                    for _ in range(6)])
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 5000) for i in range(6))
                      + summary("pass"))
            done = run_script(history, log, "--block-regression")
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertNotIn("BLOCKED", done.stderr)

    def test_empty_log_fails_loudly(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "soak.log"
            write_log(log, "nothing here\n")
            with self.assertRaises(SystemExit):
                sh.parse_log(log.read_text(encoding="utf-8"))

    def test_run_length_metrics_do_not_trend(self) -> None:
        # 实测判例（2026-12-06，mac-host 260 轮）：`slots` 中值＝轮次数 × churn_windows，
        # 跑得更久＝数字更大，与资源滞留无关。用它做趋势会让长档恒定判成劣化，
        # 因此它只归档不比较；槽位泄漏由 live_windows／live_webviews 的净增 0 门承担。
        self.assertNotIn("slots", sh.TREND_METRICS)
        for cumulative in ("churned", "invoke_ok", "events", "frames"):
            self.assertNotIn(cumulative, sh.TREND_METRICS)
        self.assertIn("live_windows", sh.TREND_METRICS)
        self.assertIn("live_webviews", sh.TREND_METRICS)

        # 端到端反向锚：与基线逐通道相同、仅轮次×10 且 slots 同步放大的长跑，
        # 在 --block-regression 下必须不红也不告警（证明退出比较真的生效）。
        with tempfile.TemporaryDirectory() as tmp:
            history = Path(tmp) / "soak.jsonl"
            write_history(history, [history_entry(1000) for _ in range(6)])
            log = Path(tmp) / "soak.log"
            write_log(log, META + "".join(curve(i * 1000, i, 1000, slots=3 + i)
                                          for i in range(60)) + summary("pass"))
            done = run_script(history, log, "--block-regression")
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertNotIn("趋势劣化", done.stderr)
            self.assertNotIn("BLOCKED", done.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
