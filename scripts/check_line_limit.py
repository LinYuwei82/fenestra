#!/usr/bin/env python3
"""质量闸门：第一方 C/C++ 源文件不得超过 500 行。

第三方 vendored 代码（如 TweetNaCl）豁免，但需在目录说明中注明。
docs/evidence/ 亦豁免：该树是真机取证原件的逐字节归档，改写即毁证据（不适用源文件行数约束）。
"""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
EXTENSIONS = {".h", ".hpp", ".c", ".cc", ".cpp", ".mm"}
EXEMPT_PREFIXES = ("updater/third_party/", "third_party/", "docs/evidence/")
LIMIT = 500


def is_exempt(relative: str) -> bool:
    if any(relative.startswith(prefix) for prefix in EXEMPT_PREFIXES):
        return True
    # 跳过构建目录（build、build-*、cmake-build-*）与 .git。
    return any(
        part == ".git" or part.startswith("build") or part.startswith("cmake-build-")
        for part in relative.split("/")[:-1]
    )


def main() -> int:
    violations: list[tuple[str, int]] = []
    for path in ROOT.rglob("*"):
        if not path.is_file() or path.suffix not in EXTENSIONS:
            continue
        relative = path.relative_to(ROOT).as_posix()
        if is_exempt(relative):
            continue
        line_count = len(path.read_text(encoding="utf-8", errors="replace").splitlines())
        if line_count > LIMIT:
            violations.append((relative, line_count))

    for relative, line_count in sorted(violations):
        print(f"{relative}: {line_count} lines (limit {LIMIT})")
    if violations:
        print(f"FAIL: {len(violations)} file(s) exceed {LIMIT} lines")
        return 1
    print(f"OK: all first-party sources <= {LIMIT} lines")
    return 0


if __name__ == "__main__":
    sys.exit(main())
