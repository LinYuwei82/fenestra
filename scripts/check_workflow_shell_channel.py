#!/usr/bin/env python3
"""质量闸门：Windows 作业里的 run 块不得依赖行尾反斜杠续行（默认壳是 pwsh）。

判据（2026-12-07 实测）：GitHub 的 windows runner 在未写 `shell:` 时用 pwsh，而 pwsh 的
续行符是反引号——`cmd arg \\` 换行 `--flag` 会被解析成「一条只带 cmd arg 与字面 \\ 的命令」
＋「把 --flag 当命令名」，于是 cmake 静默收不到后续旗标（本地 pwsh 7.7 与 runner 日志
run 47824342939/windows step4 同形：`The term '-DFENESTRA_ENABLE_UPDATER=ON' is not recognized`）。
后果不是红，而是**该平台的配置面被悄悄换掉**（updater 三旗标丢失＝v2 没被编）。

修法口径：这类块要么显式 `shell: bash`，要么把命令写成单行。本门只拦「windows 作业 ×
无 shell 或非 bash × 块内有行尾反斜杠」这一组合，其它平台的 bash 默认壳不受影响。
"""

from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
WORKFLOWS = ROOT / ".github" / "workflows"
JOB_RE = re.compile(r"^  ([A-Za-z0-9_-]+):\s*$")
RUNS_ON_RE = re.compile(r"^\s*runs-on:\s*(\S+)")
STEP_RE = re.compile(r"^\s*- name: (.*)$")
SHELL_RE = re.compile(r"^\s*shell:\s*(\S+)")
RUN_RE = re.compile(r"^(\s*)run:\s*\|?\s*$")
WIN_RE = re.compile(r"windows|self-hosted", re.IGNORECASE)


def scan(root: Path = ROOT) -> list[str]:
    violations: list[str] = []
    for wf in sorted((root / ".github" / "workflows").glob("*.yml")):
        job = "top"
        in_jobs = False
        runs_on = ""
        step = "<pre-steps>"
        shell = ""
        in_run = False
        run_indent = 0
        pending: list[tuple[int, str]] = []

        def check(lineno: int, text: str) -> None:
            if not WIN_RE.search(runs_on or ""):
                return
            if (shell or "").strip() in ("bash", "sh"):
                return
            if text.rstrip().endswith("\\"):
                violations.append(
                    f"{wf.relative_to(root).as_posix()} | job={job} | step={step} | "
                    f"shell={shell or '(默认 pwsh)'} :{lineno}: {text.strip()[:80]}"
                )

        for lineno, line in enumerate(wf.read_text(encoding="utf-8").splitlines(), start=1):
            if re.match(r"^jobs:\s*$", line):
                in_jobs = True
                continue
            if re.match(r"^\S", line):
                in_jobs = False
            m = JOB_RE.match(line)
            if m and in_jobs:
                job = m.group(1)
                runs_on = ""
                continue
            m = RUNS_ON_RE.match(line)
            if m:
                runs_on = m.group(1)
                continue
            m = STEP_RE.match(line)
            if m:
                step = m.group(1).strip()
                shell = ""
                in_run = False
                continue
            m = SHELL_RE.match(line)
            if m and not in_run:
                shell = m.group(1)
                continue
            m = RUN_RE.match(line)
            if m:
                in_run = True
                run_indent = len(m.group(1))
                continue
            if in_run:
                if line.strip() and (len(line) - len(line.lstrip())) <= run_indent:
                    in_run = False
                else:
                    check(lineno, line)
    return violations


def main() -> int:
    violations = scan()
    for item in violations:
        print(f"VIOLATION {item}")
    if violations:
        print(
            f"FAIL: {len(violations)} 处在 windows 作业的默认 pwsh 壳里用了反斜杠续行"
            "（旗标会被静默丢弃＝平台配置面被换掉）；改 shell: bash 或写成单行"
        )
        return 1
    print("OK: windows 作业的 run 块不依赖反斜杠续行（或已显式 bash）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
