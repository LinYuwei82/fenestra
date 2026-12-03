#!/usr/bin/env python3
"""质量闸门：生产代码不得调用已弃用的单参 apply_update(package)。

默认分发重载打上 [[deprecated]] 后，构建告警会在 -Werror 下拦住新调用；
测试与示例需要覆盖兼容路径，因此这里额外做一次静态扫描，避免告警被局部关闭后漏网。
"""

from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
EXTENSIONS = {".h", ".hpp", ".c", ".cc", ".cpp", ".mm"}
EXEMPT_PREFIXES = (
    "tests/",
    "updater/tests/",
    "examples/",
    "updater/src/apply.cpp",  # 弃用重载的定义本身
    "third_party/",
    "updater/third_party/",
    "generated/",
)

# 只匹配「单参数」调用：括号内没有逗号。注释行跳过。
CALL = re.compile(r"\bapply_update\s*\(([^()]*)\)")


def is_exempt(relative: str) -> bool:
    if any(relative.startswith(prefix) for prefix in EXEMPT_PREFIXES):
        return True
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
        for number, line in enumerate(
            path.read_text(encoding="utf-8", errors="replace").splitlines(), start=1
        ):
            stripped = line.strip()
            if stripped.startswith("//") or stripped.startswith("*"):
                continue
            for match in CALL.finditer(line):
                args = match.group(1).strip()
                if args and "," not in args:
                    violations.append((relative, number))

    for relative, number in sorted(violations):
        print(f"{relative}:{number}: deprecated apply_update(package) call")
    if violations:
        print(
            f"FAIL: {len(violations)} production call(s) use apply_update(package); "
            "pass ApplyStrategy explicitly"
        )
        return 1
    print("OK: no production code calls deprecated apply_update(package)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
