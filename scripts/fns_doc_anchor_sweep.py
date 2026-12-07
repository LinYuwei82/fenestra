#!/usr/bin/env python3
"""文档 path:line 锚点现读器（仓内面＋跨仓面）。

用法：
    python3 scripts/fns_doc_anchor_sweep.py [--pin REV] [--strict] [--gate-cross]

判据分四层（互不遮蔽，也互不冒充对方）：
  HARD   仓内锚越界／两侧都找不到路径＝本仓文档缺陷，`--strict` 时 exit 1。
  CROSS  跨仓锚（路径落在他仓）越界＝**记账不进门**：他仓自成链，本仓 CI 对它不负责。
  SHADOW 同名录像：本仓树内有该路径但越界，而他仓同名件界内——多为文档写了
         他仓件却撞上本仓短路径（判例＝`generated/command_registry.gen.cpp`）。
  AMBIG  路径在多个仓都命中：只在**每个候选都越界**时才算 CROSS（否则放行并计数）。

三条消歧（少任一条都会造假阳性，判例见 docs/updater-electron-comparison.md §12）：
  - CMakeLists 条目写法 `<源文件名> :<行号>` ＝「该条目在 CMakeLists 的第 N 行」，非源文件行号。
  - 文档常省前缀写短路径（`src/generator.cpp`＝`tools/cmdgen/src/generator.cpp`、
    `ipc_smoke/main.cpp`＝`examples/ipc_smoke/main.cpp`、`include/mote/x.h`＝模块根下同名件）：
    先按全路径，再按「唯一后缀命中」补全；多后缀命中不猜。
  - 仓名前缀写法（`mdpad/CMakeLists.txt`）＝该仓根下的相对路径，剥掉仓名再解析。

行号一律读 blob（`git show REV:path`），不读工作区：工作区可被并行会话改脏，长度不可信
（实测同一件工作区 98 行 vs HEAD 48 行的漂移窗）。
"""
from __future__ import annotations

import argparse
import pathlib
import re
import subprocess
import sys

ANCHOR = re.compile(
    r"`([A-Za-z0-9_./-]+\.(?:h|hpp|cpp|cc|inc|txt|yml|json|py|ts))`?\s*:(\d+)(?:-(\d+))?"
)
SOURCE_ENTRY = re.compile(r"[A-Za-z0-9_./-]+\.(?:h|hpp|cpp|cc|inc)")
SKIP_DOC_PREFIX = ("docs/evidence/", "node_modules/", "third_party/", "vendor/")
# 真源仓清单：他仓 staging 副本（mdpad-e2e／xiaotu-inventory-2 等）不入列，避免同名多命中噪声
SIBLING_REPOS = ("mdpad", "mote", "dev_card_cpp", "relayup", "site", "xiaotu-inventory")


def git(root: pathlib.Path, *args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--pin", default="HEAD", help="本仓行号所钉的树（默认 HEAD）")
    ap.add_argument("--strict", action="store_true", help="HARD 非空时 exit 1")
    ap.add_argument("--gate-cross", action="store_true", help="连 CROSS 一起拦")
    args = ap.parse_args()

    fen = pathlib.Path(__file__).resolve().parent.parent
    pin = args.pin

    roots = {"fen": fen}
    for s in SIBLING_REPOS:
        p = fen.parent / s
        if p.is_dir():
            roots[s] = p

    tracked: dict[str, list[str]] = {}
    for tag, root in roots.items():
        r = git(root, "ls-files")
        tracked[tag] = r.stdout.splitlines() if r.returncode == 0 else []
    by_rel = {tag: set(v) for tag, v in tracked.items()}
    by_base: dict[str, list[str]] = {}
    for rel in tracked["fen"]:
        by_base.setdefault(pathlib.Path(rel).name, []).append(rel)

    def suffix_unique(tag: str, path: str) -> str | None:
        cands = [r for r in tracked[tag] if r.endswith("/" + path)]
        return cands[0] if len(cands) == 1 else None

    len_cache: dict[tuple[str, str], int | None] = {}

    def lines(tag: str, rel: str) -> int | None:
        key = (tag, rel)
        if key not in len_cache:
            rev = pin if tag == "fen" else "HEAD"
            r = git(roots[tag], "show", f"{rev}:{rel}")
            len_cache[key] = len(r.stdout.splitlines()) if r.returncode == 0 else None
        return len_cache[key]

    entries: dict[str, set[int]] = {}
    for i, line in enumerate(
        (git(fen, "show", f"{pin}:CMakeLists.txt").stdout.splitlines()), 1
    ):
        if SOURCE_ENTRY.fullmatch(line.strip()):
            entries.setdefault(pathlib.Path(line.strip()).name, set()).add(i)

    docs = [
        f
        for f in git(fen, "ls-files", "*.md").stdout.splitlines()
        if not f.startswith(SKIP_DOC_PREFIX)
    ]
    counts = dict.fromkeys(
        ("checked", "in-tree", "bare", "cmake-entry", "cross", "shorthand", "ambig",
         "ambig-bare", "shadow"), 0
    )
    hard: list[str] = []
    cross: list[str] = []
    shadow: list[str] = []
    for doc in docs:
        for lineno, line in enumerate(
            (fen / doc).read_text(errors="replace").splitlines(), 1
        ):
            for m in ANCHOR.finditer(line):
                path, a = m.group(1), int(m.group(2))
                b = int(m.group(3) or a)
                counts["checked"] += 1
                # 优先级：本仓精确 > 他仓精确（多命中只在「全都越界」时记 CROSS）>
                # 唯一后缀补全（本仓优先）> 断链。他仓命中永不顶掉本仓精确命中，
                # 只在「本仓越界而他仓界内」时降级成 SHADOW（判例＝generated/command_registry.gen.cpp）。
                hits: list[tuple[str, str]] = []
                if path in by_rel["fen"]:
                    hits.append(("fen", path))
                else:
                    for tag in roots:
                        if tag != "fen" and path in by_rel[tag]:
                            hits.append((tag, path))
                        if tag != "fen" and path.split("/")[0] == tag:
                            strip = path.split("/", 1)[1]
                            if strip in by_rel[tag]:
                                hits.append((tag, strip))
                    if not hits:
                        suf = suffix_unique("fen", path) if "/" in path else None
                        if suf:
                            hits.append(("fen", suf))
                        elif "/" in path:
                            for tag in roots:
                                if tag != "fen":
                                    s2 = suffix_unique(tag, path)
                                    if s2:
                                        hits.append((tag, s2))
                    if not hits and "/" not in path:
                        cands = by_base.get(path, [])
                        if len(cands) == 1:
                            hits.append(("fen", cands[0]))
                        else:
                            # 裸名多命中＝不猜（判例＝app.h 在 kernel/updater 两侧同名）
                            counts["ambig-bare"] += 1
                            continue
                    if not hits:
                        hard.append(f"NO-SUCH-PATH {doc}:{lineno} `{path}:{a}-{b}`")
                        continue
                if a in entries.get(pathlib.Path(path).name, set()) or (
                    hits[0][0] == "fen"
                    and a in entries.get(pathlib.Path(hits[0][1]).name, set())
                ):
                    counts["cmake-entry"] += 1
                    continue
                fens = [h for h in hits if h[0] == "fen"]
                others = [h for h in hits if h[0] != "fen"]
                if len(others) > 1:
                    counts["ambig"] += 1
                if fens:
                    tag, rel = fens[0]
                    counts["in-tree" if rel == path else ("bare" if "/" not in path else "shorthand")] += 1
                    n = lines(tag, rel)
                    if n is None:
                        hard.append(f"MISSING-FILE {doc}:{lineno} `{path}` -> {rel}")
                    elif b > n:
                        alt = None
                        for t in roots:
                            if t == "fen":
                                continue
                            r = (
                                path
                                if path in by_rel[t]
                                else (suffix_unique(t, path) if "/" in path else None)
                            )
                            if r and (lines(t, r) or 0) >= b:
                                alt = (t, r, lines(t, r))
                                break
                        if alt:
                            counts["shadow"] += 1
                            shadow.append(
                                f"{doc}:{lineno} `{path}:{a}-{b}` 本仓 {rel} len={n} 越界，"
                                f"他仓 {alt[0]}:{alt[1]} len={alt[2]} 界内"
                            )
                        else:
                            hard.append(
                                f"OUT-OF-RANGE {doc}:{lineno} {rel}:{a}-{b} len={n}"
                            )
                else:
                    lens = [(t, r, lines(t, r)) for t, r in others]
                    if all(x[2] is not None and b > x[2] for x in lens):
                        t, r, n = lens[0]
                        cross.append(
                            f"OUT-OF-RANGE {doc}:{lineno} {t}:{r}:{a}-{b} len={n}"
                        )

    print(
        f"pin={pin} docs={len(docs)} "
        + " ".join(f"{k}={v}" for k, v in counts.items())
        + f" HARD={len(hard)} CROSS={len(cross)} SHADOW={len(shadow)}"
    )
    for x in hard:
        print(f"  [HARD] {x}")
    for x in cross:
        print(f"  [CROSS] {x}")
    for x in shadow:
        print(f"  [SHADOW] {x}")
    if args.strict and (hard or (args.gate_cross and cross)):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
