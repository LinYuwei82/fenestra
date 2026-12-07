#!/usr/bin/env python3
"""质量闸门：.cmake 测试 harness 的中文判据不得走 OUTPUT_VARIABLE 管道。

判据（缺陷 D6）：Windows 上 execute_process 的 OUTPUT_VARIABLE 会把子进程字节按系统
ANSI 码页解码后再当 UTF-8 用（chcp 936 真机实测），于是 harness 里的中文
if(... MATCHES "...") / STREQUAL 判据永不成立；文件通道（OUTPUT_FILE＋file(READ)）
才是字节透明的。同仓先例＝scripts/test_cli_release.cmake:29-31 的注释判例。

结构式修法＝禁用「管道捕获的变量」参与含非 ASCII 字面串的比较，而不是放宽比较或
加豁免名单。捕获改走 OUTPUT_FILE＋file(READ) 后本门自然放行。
"""

from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
NON_ASCII = re.compile(r"[^\x00-\x7f]")
# execute_process 块里的 OUTPUT_VARIABLE / ERROR_VARIABLE 目标名。
CAPTURE = re.compile(r"\b(?:OUTPUT_VARIABLE|ERROR_VARIABLE)\s+([A-Za-z_][A-Za-z0-9_]*)")
# 比较型判据行：变量以裸名或 ${} 形式出现在 MATCHES／STREQUAL 同一行。
COMPARE = re.compile(r"\b(?:MATCHES|STREQUAL)\b")


def cmake_files(root: Path) -> list[Path]:
    found = []
    for path in root.rglob("*.cmake"):
        relative = path.relative_to(root).as_posix()
        if any(
            part == ".git" or part.startswith("build") or part.startswith("cmake-build-")
            for part in relative.split("/")[:-1]
        ):
            continue
        found.append(path)
    return sorted(found)


def captured_names(text: str) -> set[str]:
    names = set(CAPTURE.findall(text))
    # 单跳别名：set(alias ${cap}／${cap}...)——捕获值常被转手一次再参与比较。
    alias = re.compile(r"set\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s+([^)]*)\)", re.IGNORECASE)
    for _ in range(3):
        before = len(names)
        for match in alias.finditer(text):
            target, value = match.group(1), match.group(2)
            if any(name in names for name in re.findall(r"[A-Za-z_][A-Za-z0-9_]*", value)):
                names.add(target)
        if len(names) == before:
            break
    return names


def references(line: str, names: set[str]) -> bool:
    for name in names:
        if re.search(r"\$\{" + re.escape(name) + r"\}", line):
            return True
        if re.search(r"(?<![A-Za-z0-9_])" + re.escape(name) + r"(?![A-Za-z0-9_])", line):
            return True
    return False


def scan(root: Path) -> list[str]:
    violations: list[str] = []
    for path in cmake_files(root):
        relative = path.relative_to(root).as_posix()
        text = path.read_text(encoding="utf-8", errors="replace")
        names = captured_names(text)
        if not names:
            continue
        for lineno, line in enumerate(text.splitlines(), start=1):
            if COMPARE.search(line) and NON_ASCII.search(line) and references(line, names):
                violations.append(f"{relative}:{lineno}: {line.strip()}")
    return violations


def main(root: Path = ROOT) -> int:
    violations = scan(root)

    for item in violations:
        print(f"VIOLATION {item}")
    if violations:
        print(
            f"FAIL: {len(violations)} 处比较判据引用了 OUTPUT_VARIABLE 捕获值且含非 ASCII "
            "字面串（Windows ANSI 码页下永不成立，改用 OUTPUT_FILE＋file(READ)）"
        )
        return 1
    print("OK: .cmake harness 的非 ASCII 比较判据均走文件通道")
    return 0


if __name__ == "__main__":
    sys.exit(main())
