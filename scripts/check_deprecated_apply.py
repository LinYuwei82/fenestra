#!/usr/bin/env python3
"""质量闸门：除专门的兼容性测试外，不得调用已弃用的单参 apply_update(package)
与单参 relaunch(executable)（fenestra#6 §7.3/§13）。

默认分发重载打上 [[deprecated]] 后，构建告警会拦住新调用；静态扫描再补一层防线，
避免告警被局部关闭后漏网。旧重载只在 apply_test.cpp 中验证，其他测试和示例也不能扩散。
可选参数：待扫描的仓库根目录（消费方仓库迁移后同样受此防线约束，如 mdpad）。
"""

from pathlib import Path
import re
import sys

ROOT = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[1]
EXTENSIONS = {".h", ".hpp", ".c", ".cc", ".cpp", ".mm"}
EXEMPT_FILES = {
    # 唯一允许调用旧重载的测试文件：它必须继续验证兼容分发行为。
    "updater-back/tests/apply_test.cpp",
}
EXEMPT_PREFIXES = (
    "third_party/",
    "crypto/third_party/",
    "generated/",
)

# 只匹配「单参数」调用：括号内没有逗号。注释行跳过。
CALL = re.compile(r"\bapply_update\s*\(([^()]*)\)")
CALL_RELAUNCH = re.compile(r"\brelaunch\s*\(([^()]*)\)")
# apply.cpp 中弃用重载的定义不是调用；其余位于该文件的调用仍须接受检查。
DEFINITION = re.compile(
    r"^\s*std::expected<\s*(?:fs::path|std::filesystem::path),\s*UpdateError\s*>"
    r"\s+apply_update\s*\("
)
# 同理：单参 relaunch 的声明/定义行（含 apply.cpp 里转调双参的兼容壳）。
DEFINITION_RELAUNCH = re.compile(r"^\s*bool\s+relaunch\s*\(")


def is_exempt(relative: str) -> bool:
    if relative in EXEMPT_FILES:
        return True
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
            if DEFINITION.match(line) or DEFINITION_RELAUNCH.match(line):
                continue
            for pattern in (CALL, CALL_RELAUNCH):
                for match in pattern.finditer(line):
                    args = match.group(1).strip()
                    if args and "," not in args:
                        violations.append((relative, number))

    for relative, number in sorted(violations):
        print(f"{relative}:{number}: deprecated single-arg apply_update(package)/relaunch(executable) call")
    if violations:
        print(
            f"FAIL: {len(violations)} call(s) use deprecated single-arg apply_update/relaunch; "
            "pass ApplyStrategy / restart argv explicitly "
            "(only apply_test.cpp may test the legacy overloads)"
        )
        return 1
    print(
        "OK: deprecated apply_update(package)/relaunch(executable) confined to "
        "their definitions and compatibility test"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
