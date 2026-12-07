#!/usr/bin/env python3
"""check_workflow_shell_channel.py 的契约回归测试（stdlib unittest，无 pytest 依赖）。

契约＝windows 作业的默认壳是 pwsh，行尾反斜杠不是续行符⇒旗标静默丢失。门要拦的正是
「windows × 非 bash 壳 × 反斜杠续行」这一组合，且不能误伤 bash 写法与 Linux 作业。
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check_workflow_shell_channel as gate  # noqa: E402

BAD_NO_SHELL = """\
name: ci
on: push
jobs:
  windows:
    runs-on: windows-2022
    steps:
      - name: Configure
        run: |
          cmake -S . -B b -G "Visual Studio 17 2022" -A x64 \\
            -DFENESTRA_ENABLE_UPDATER=ON
"""
GOOD_BASH = BAD_NO_SHELL.replace("      - name: Configure\n", "      - name: Configure\n        shell: bash\n")
GOOD_ONELINE = """\
name: ci
on: push
jobs:
  windows:
    runs-on: windows-2022
    steps:
      - name: Configure
        run: cmake -S . -B b -A x64 -DFENESTRA_ENABLE_UPDATER=ON
"""
GOOD_LINUX = BAD_NO_SHELL.replace("windows-2022", "ubuntu-24.04")
BAD_PWSH = BAD_NO_SHELL.replace("      - name: Configure\n", "      - name: Configure\n        shell: pwsh\n")


class GateTest(unittest.TestCase):
    def scan_yaml(self, text: str) -> list[str]:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            wf = root / ".github" / "workflows"
            wf.mkdir(parents=True)
            (wf / "ci.yml").write_text(text, encoding="utf-8")
            return gate.scan(root)

    def test_windows_default_shell_with_continuation_is_red(self) -> None:
        hits = self.scan_yaml(BAD_NO_SHELL)
        self.assertEqual(len(hits), 1, hits)
        self.assertIn("job=windows", hits[0])
        self.assertIn("step=Configure", hits[0])
        self.assertIn("默认 pwsh", hits[0])

    def test_explicit_bash_passes(self) -> None:
        self.assertEqual(self.scan_yaml(GOOD_BASH), [])

    def test_single_line_passes(self) -> None:
        self.assertEqual(self.scan_yaml(GOOD_ONELINE), [])

    def test_linux_job_untouched(self) -> None:
        # 非 windows 作业的默认壳是 bash，反斜杠续行合法，不得误伤。
        self.assertEqual(self.scan_yaml(GOOD_LINUX), [])

    def test_explicit_pwsh_still_red(self) -> None:
        self.assertEqual(len(self.scan_yaml(BAD_PWSH)), 1, "显式 pwsh 同属该陷阱")

    def test_repository_is_green(self) -> None:
        self.assertEqual(gate.scan(HERE.parent), [])


if __name__ == "__main__":
    unittest.main()
