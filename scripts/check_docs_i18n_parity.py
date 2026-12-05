#!/usr/bin/env python3
"""质量闸门：中英文档对的事实源一致性（fenestra#11 判据「翻译不产生双份事实源」）。

对每个 `docs/en/<name>.md`，要求对应中文篇 `docs/<name>.md` 存在，且：

1. 两侧 include 序列（路径与顺序）逐条相等——可执行内容只有一份真源；
2. 两侧均不得内联 fenced 代码块——代码一律来自 `docs/_shared/snippets/`；
3. 两侧 include 目标文件必须存在；
4. 两侧 H2 节数相等、显式锚点集合相等——章节结构不分叉；
5. 英文篇不得残留中日韩文字。

未配英文副本的中文篇不受约束（迁移按 WP 分批，不做全量强制）。
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
EN_DIR = DOCS / "en"

FENCE = re.compile(r"^[ ]*```\w*[ ]*$")
INCLUDE = re.compile(r'^[ ]*--8<-- "(.+?)"[ ]*$')
HEADING_H2 = re.compile(r"^## (?!#)")
ANCHOR_BRACE = re.compile(r"\{#([A-Za-z0-9_-]+)\}")
ANCHOR_HTML = re.compile(r'<a id="([^"]+)">')
CJK = re.compile(r"[\u3400-\u9fff\uf900-\ufaff\u3040-\u30ff]")


def fences(text: str) -> int:
    """内联代码块数（开闭算一块；include 语句行本身不是围栏）。"""
    blocks = 0
    inside = False
    for line in text.split("\n"):
        if not FENCE.match(line):
            continue
        if inside:
            inside = False
        else:
            blocks += 1
            inside = True
    return blocks


def includes(text: str) -> list[str]:
    return [m.group(1).strip() for line in text.split("\n") if (m := INCLUDE.match(line))]


def anchors(text: str) -> list[str]:
    found = ANCHOR_BRACE.findall(text) + ANCHOR_HTML.findall(text)
    return sorted(found)


def check_pair(zh: Path, en: Path) -> list[str]:
    problems: list[str] = []
    zh_text = zh.read_text(encoding="utf-8")
    en_text = en.read_text(encoding="utf-8")
    zh_rel = zh.relative_to(ROOT).as_posix()
    en_rel = en.relative_to(ROOT).as_posix()

    zh_includes = includes(zh_text)
    en_includes = includes(en_text)
    if zh_includes != en_includes:
        problems.append(
            f"{en_rel}: include 序列与 {zh_rel} 不一致 "
            f"(zh={len(zh_includes)} en={len(en_includes)})"
        )
    if not en_includes:
        problems.append(f"{en_rel}: 未引用任何共享片段（等于整篇复制翻译）")

    for label, text in ((zh_rel, zh_text), (en_rel, en_text)):
        inline = fences(text)
        if inline > 0:
            problems.append(f"{label}: 残留 {inline} 个内联代码块，应抽入 docs/_shared/snippets/")

    for snippet in set(en_includes) | set(zh_includes):
        if not (DOCS / snippet).is_file():
            problems.append(f"{en_rel}: include 目标不存在：docs/{snippet}")

    zh_h2 = sum(1 for line in zh_text.split("\n") if HEADING_H2.match(line))
    en_h2 = sum(1 for line in en_text.split("\n") if HEADING_H2.match(line))
    if zh_h2 != en_h2:
        problems.append(f"{en_rel}: H2 节数 {en_h2} != {zh_rel} 的 {zh_h2}")
    if anchors(zh_text) != anchors(en_text):
        problems.append(f"{en_rel}: 锚点集合与 {zh_rel} 不一致")

    # 行内代码视为逐字工具输出，允许非 ASCII；只检查散文里的中文残留。
    prose = re.sub(r"`[^`\n]*`", "", en_text)
    leftovers = CJK.findall(prose)
    if leftovers:
        sample = "".join(leftovers[:8])
        problems.append(f"{en_rel}: 散文残留中文 {len(leftovers)} 处（首块样本：{sample}）")
    return problems


def main() -> int:
    if not EN_DIR.is_dir():
        print("OK: 无 docs/en/ 目录（尚未开始英文版），跳过")
        return 0

    problems: list[str] = []
    pairs = 0
    for en in sorted(EN_DIR.rglob("*.md")):
        zh = DOCS / en.relative_to(EN_DIR)
        if not zh.is_file():
            problems.append(f"{en.relative_to(ROOT).as_posix()}: 缺少对应中文篇 {zh.name}")
            continue
        pairs += 1
        problems.extend(check_pair(zh, en))

    for problem in problems:
        print(problem)
    if problems:
        print(f"FAIL: 中英文档对一致性 {len(problems)} 项违规（配对 {pairs} 篇）")
        return 1
    print(f"OK: {pairs} 篇中英文档对共享同一份代码片段真源")
    return 0


if __name__ == "__main__":
    sys.exit(main())
