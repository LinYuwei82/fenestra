#!/usr/bin/env python3
"""生成轻量 SBOM：扫描 vendored 依赖目录并列出许可证文件。

输出为确定性 JSON（排序稳定、不含时间戳），便于 CI 归档与审计比对。
"""

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEPENDENCY_ROOTS = ("third_party", "updater/third_party")
LICENSE_PREFIXES = ("LICENSE", "COPYING", "NOTICE")


def license_files(path: Path) -> list[str]:
    files = []
    for candidate in sorted(path.rglob("*")):
        if candidate.is_file() and candidate.name.upper().startswith(LICENSE_PREFIXES):
            files.append(candidate.relative_to(path).as_posix())
    return files


def component(path: Path) -> dict:
    return {
        "name": path.name,
        "path": path.relative_to(ROOT).as_posix(),
        "license_files": license_files(path),
    }


def main(argv: list[str]) -> int:
    output: Path | None = None
    if "--output" in argv:
        index = argv.index("--output")
        if index + 1 >= len(argv):
            print("usage: gen_sbom.py [--output PATH]", file=sys.stderr)
            return 2
        output = Path(argv[index + 1])

    components = []
    for root_name in DEPENDENCY_ROOTS:
        root = ROOT / root_name
        if not root.is_dir():
            continue
        components.extend(component(item) for item in sorted(root.iterdir()) if item.is_dir())

    document = {"format": "fenestra-sbom/1", "components": components}
    text = json.dumps(document, indent=2, ensure_ascii=False) + "\n"
    if output is not None:
        output.write_text(text, encoding="utf-8")
        print(f"SBOM: {len(components)} component(s) -> {output}")
    else:
        print(text, end="")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
