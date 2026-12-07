#!/usr/bin/env python3
"""更新器 v2 的 CMake 锚点格子现读器（把「插几行就整体漂移」的手工换算变成一条命令）。

用法：
    python3 scripts/fns_cmake_anchor_cells.py [--md|--json] [--ref <rev>] [--file <path>]

默认读工作树；`--ref` 走 `git show <rev>:CMakeLists.txt` 读某个提交时的树（只读，不落盘）。
每格按**字面定位串**取行号；任一格 0 命中＝非零退出并打 `MISS`，因此它既是换算器也是漂移门。
口径边界：行号只对**被读的那棵树**有效；文档里引用本表须同时钉树 sha（见 code-wiki/08-updater.md §11.7）。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CMAKE_REL = "CMakeLists.txt"

# (格子名, 字面定位串, 取第几处命中, 排除串)  —— 串必须逐字出现在目标行，改动定位串等于改动表格契约。
# 排除串用于同前缀目标（v2 的 `fns_updater` 会撞上归档的 `fns_updater_back`）。
CELLS: list[tuple[str, str, int, str]] = [
    ("v2 模块门", "option(FENESTRA_ENABLE_UPDATER ", 1, ""),
    ("v2 库目标", "add_library(fns_updater STATIC", 1, ""),
    ("v2 源列表尾", "updater/src/async.cpp", 1, ""),
    ("v2 include 目录", "target_include_directories(fns_updater PUBLIC", 1, ""),
    ("v2 link", "target_link_libraries(fns_updater", 1, "fns_updater_back"),
    ("v2 单测首格", "add_test(NAME error COMMAND ", 1, ""),
    ("v2 单测末格", "add_test(NAME async_download COMMAND ", 1, ""),
    # 契约这条是**折行注册**（`add_test(NAME release_chain_v2` 换行后才 `COMMAND`），故不带 ` COMMAND `。
    ("契约用例", "add_test(NAME release_chain_v2", 1, ""),
    ("fns-sign 模块门", "option(FENESTRA_ENABLE_SIGN", 1, ""),
    ("fns-sign 可执行", "add_executable(fns-sign", 1, ""),
    ("归档模块门", "option(FENESTRA_ENABLE_UPDATER_BACK", 1, ""),
    ("归档首个 if", "if(FENESTRA_ENABLE_UPDATER_BACK)", 1, ""),
    ("归档 include 目录", "updater-back/include", 1, ""),
]
# 额外抽样格：v2 注册区内按名字点名的用例（存在性随功能轮变化，故 0 命中不算失败）。
SPOT_CASES = ["channel", "feed", "download_verify", "security_level", "pkg_sign",
              "cancel_event", "electron_feed", "electron_chain", "async_download"]


def load_lines(ref: str | None, file_arg: str | None) -> list[str]:
    if file_arg:
        return Path(file_arg).read_text(encoding="utf-8").splitlines()
    if ref:
        out = subprocess.run(
            ["git", "-C", str(ROOT), "show", f"{ref}:{CMAKE_REL}"],
            capture_output=True,
            text=True,
            check=True,
        ).stdout
    else:
        out = (ROOT / CMAKE_REL).read_text(encoding="utf-8")
    return out.splitlines()


def find(lines: list[str], needle: str, nth: int, exclude: str = "") -> int:
    """返回第 nth 处命中的 1-based 行号（含 exclude 的行跳过）；无命中返回 0。"""
    seen = 0
    for idx, line in enumerate(lines, start=1):
        if needle in line and (not exclude or exclude not in line):
            seen += 1
            if seen == nth:
                return idx
    return 0


def build(lines: list[str]) -> tuple[dict[str, int], list[str], int]:
    cells: dict[str, int] = {}
    missing: list[str] = []
    for name, needle, nth, exclude in CELLS:
        hit = find(lines, needle, nth, exclude)
        cells[name] = hit
        if hit == 0:
            missing.append(f"MISS {name}（定位串 {needle!r} 0 命中）")

    lo = cells.get("v2 单测首格", 0)
    hi = cells.get("v2 单测末格", 0)
    v2_tests = 0
    if lo and hi and hi >= lo:
        v2_tests = sum(1 for line in lines[lo - 1 : hi] if "add_test(NAME" in line)
    cells["v2 单测项数"] = v2_tests

    for case in SPOT_CASES:
        # 带 ` COMMAND ` 才精确：`add_test(NAME channel` 会撞归档格 `channel_back`（:364）。
        hit = find(lines, f"add_test(NAME {case} COMMAND ", 1)
        if hit:
            cells[f"用例 {case}"] = hit
    return cells, missing, v2_tests


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--ref", help="读取该提交的树（git show <rev>:CMakeLists.txt）")
    ap.add_argument("--file", help="改读指定文件（供变异自证用）")
    ap.add_argument("--json", action="store_true", help="输出 JSON")
    ap.add_argument("--md", action="store_true", help="输出 Markdown 表")
    args = ap.parse_args()

    lines = load_lines(args.ref, args.file)
    cells, missing, _ = build(lines)
    pin = args.ref or (args.file or "工作树")

    if args.json:
        print(json.dumps({"pin": pin, "lines": len(lines), "cells": cells}, ensure_ascii=False, indent=2))
    else:
        print(f"pin={pin} 总行数={len(lines)}")
        for name, _needle, _nth, _exclude in CELLS:
            print(f"| {name} | `:{cells[name]}` |")
        print(f"| v2 单测项数 | {cells['v2 单测项数']} |")
        for key in sorted(k for k in cells if k.startswith("用例 ")):
            print(f"| {key} | `:{cells[key]}` |")

    if missing:
        for item in missing:
            print(item, file=sys.stderr)
        return 1
    if not cells["v2 单测项数"]:
        print("MISS v2 单测项数＝首末格未夹出注册区", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
