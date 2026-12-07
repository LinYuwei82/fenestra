#!/usr/bin/env python3
"""文档 path:line 锚点现读器（仓内面＋跨仓面＋历史钉树面）。

用法：
    python3 scripts/fns_doc_anchor_sweep.py [--pin REV] [--strict] [--gate-cross] [--fen-only]

判据分四层（互不遮蔽，也互不冒充对方）：
  HARD   仓内锚越界／两侧都找不到路径／钉的 rev 解析不了＝本仓文档缺陷，`--strict` 时 exit 1。
  CROSS  跨仓锚（路径落在他仓）越界＝**记账不进门**：他仓自成链，本仓 CI 对它不负责。
  SHADOW 同名录像：本仓树内有该路径但越界，而他仓同名件界内——多为文档写了
         他仓件却撞上本仓短路径（判例＝`generated/command_registry.gen.cpp`）。
  AMBIG  路径在多个仓都命中：只在**每个候选都越界**时才算 CROSS（否则放行并计数）。

`--fen-only`＝CI 口径（工作流里没有兄弟仓检出）：
  - 带仓名前缀的锚（`mdpad/…`／`mote/…`）＝作者已声明归属他仓，本仓无该检出时**跳过并记
    `cross-skip`**，不得折成断链（否则 8 格声明式跨仓锚在 runner 上全红）。
  - 未声明前缀、本仓树里又没有的裸路径＝**无从判定它属于哪个仓**，只记 `UNRESOLVED` 报告、
    不进门（实测本仓文档有约 290 格裸他仓锚，如 `src/main.cpp:127`＝mdpad、`http.h:…`＝relayup）。
  代价如实披露：CI 面因此**不拦「本仓件被改名后的裸路径断链」**，该项只在本地全量口径判；
  越界（行号漂移）与钉树不实两类在 CI 面照旧拦得住——这正是本门要防的主类。

四条消歧（少任一条都会造假阳性，判例见 docs/updater-electron-comparison.md §12）：
  - CMakeLists 条目写法 `<源文件名> :<行号>` ＝「该条目在 CMakeLists 的第 N 行」，非源文件行号。
  - 文档常省前缀写短路径（`src/generator.cpp`＝`tools/cmdgen/src/generator.cpp`、
    `ipc_smoke/main.cpp`＝`examples/ipc_smoke/main.cpp`、`include/mote/x.h`＝模块根下同名件）：
    先按全路径，再按「唯一后缀命中」补全；多后缀命中不猜。
  - 仓名前缀写法（`mdpad/CMakeLists.txt`）＝该仓根下的相对路径，剥掉仓名再解析。
  - **钉树写法 `path@rev:line`** ＝该行号属于 rev 这棵树（历史锚、搬家前路径、下游拆分前基线）。
    路径清单、行长、CMakeLists 条目线全部改从 rev 读，所以钉树**不是逃逸口**：号在那棵树里也越界、
    那棵树里没有该路径、或 rev 本身解析不了，照样 HARD。未钉＝按 `--pin`（他仓默认 HEAD）读。
    注意：钉树锚需要**完整历史**，CI 里须 `actions/checkout` 带 `fetch-depth: 0`。

行号一律读 blob（`git show REV:path`），不读工作区：工作区可被并行会话改脏，长度不可信
（实测同一件工作区 98 行 vs HEAD 48 行的漂移窗）。路径清单同理走 `ls-tree REV`，不用 `ls-files`。
"""
from __future__ import annotations

import argparse
import pathlib
import re
import subprocess
import sys

ANCHOR = re.compile(
    r"`([A-Za-z0-9_./-]+\.(?:h|hpp|cpp|cc|inc|txt|yml|json|py|ts))"
    r"(?:@([0-9a-zA-Z_~^./-]{2,40}))?`?\s*:(\d+)(?:-(\d+))?"
)
SOURCE_ENTRY = re.compile(r"[A-Za-z0-9_./-]+\.(?:h|hpp|cpp|cc|inc)")
SKIP_DOC_PREFIX = ("docs/evidence/", "node_modules/", "third_party/", "vendor/")
# 真源仓清单：他仓 staging 副本（mdpad-e2e／xiaotu-inventory-2 等）不入列，避免同名多命中噪声
SIBLING_REPOS = ("mdpad", "mote", "dev_card_cpp", "relayup", "site", "xiaotu-inventory")


def git(root: pathlib.Path, *args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--pin", default="HEAD", help="未钉树锚点的本仓所钉之树（默认 HEAD）")
    ap.add_argument("--strict", action="store_true", help="HARD 非空时 exit 1")
    ap.add_argument("--gate-cross", action="store_true", help="连 CROSS 一起拦")
    ap.add_argument("--fen-only", action="store_true",
                    help="CI 口径：无兄弟仓检出时，声明式跨仓锚跳过、不可判的裸路径只报不拦")
    args = ap.parse_args()

    fen = pathlib.Path(__file__).resolve().parent.parent
    pin = args.pin

    roots = {"fen": fen}
    for s in SIBLING_REPOS:
        p = fen.parent / s
        if p.is_dir():
            roots[s] = p

    # (仓, 树) -> 该树的文件清单／裸名索引／CMakeLists 源条目行号；rev 解析不了 -> None
    trees: dict[tuple[str, str], dict | None] = {}

    def tree(tag: str, rev: str) -> dict | None:
        key = (tag, rev)
        if key in trees:
            return trees[key]
        r = git(roots[tag], "ls-tree", "-r", "--name-only", rev)
        if r.returncode != 0:
            trees[key] = None
            return None
        files = r.stdout.splitlines()
        by_base: dict[str, list[str]] = {}
        for rel in files:
            by_base.setdefault(pathlib.Path(rel).name, []).append(rel)
        entries: dict[str, set[int]] = {}
        c = git(roots[tag], "show", f"{rev}:CMakeLists.txt")
        if c.returncode == 0:
            for i, line in enumerate(c.stdout.splitlines(), 1):
                s = line.strip()
                if SOURCE_ENTRY.fullmatch(s):
                    entries.setdefault(pathlib.Path(s).name, set()).add(i)
        trees[key] = {"files": set(files), "by_base": by_base, "entries": entries}
        return trees[key]

    len_cache: dict[tuple[str, str, str], int | None] = {}

    def lines(tag: str, rel: str, rev: str) -> int | None:
        key = (tag, rel, rev)
        if key not in len_cache:
            r = git(roots[tag], "show", f"{rev}:{rel}")
            len_cache[key] = len(r.stdout.splitlines()) if r.returncode == 0 else None
        return len_cache[key]

    def suffix_unique(t: dict, path: str) -> str | None:
        cands = [r for r in t["files"] if r.endswith("/" + path)]
        return cands[0] if len(cands) == 1 else None

    def default_rev(tag: str) -> str:
        return pin if tag == "fen" else "HEAD"

    def resolve(path: str, rev: str | None) -> tuple[str, list[tuple[str, str]], int]:
        """返回 (状态, 命中候选, ambig-bare 增量)。状态：ok / badrev / miss。"""
        base_rev = rev or pin
        ft = tree("fen", base_rev)
        others = {t: tree(t, rev or "HEAD") for t in roots if t != "fen"}
        # rev 在**所有**仓都解析不了才记 BAD-REV：跨仓钉树（mote／xiaotu 的基线）本就不在本仓里
        if ft is None and all(v is None for v in others.values()):
            return "badrev", [], 0
        hits: list[tuple[str, str]] = []
        if ft is not None and path in ft["files"]:
            return "ok", [("fen", path)], 0
        for tag, tr in others.items():
            if tr is None:
                continue
            if path in tr["files"]:
                hits.append((tag, path))
            if path.split("/")[0] == tag:
                strip = path.split("/", 1)[1]
                if strip in tr["files"]:
                    hits.append((tag, strip))
        if not hits:
            suf = suffix_unique(ft, path) if (ft and "/" in path) else None
            if suf:
                hits.append(("fen", suf))
            elif "/" in path:
                for tag, tr in others.items():
                    if tr is None:
                        continue
                    s2 = suffix_unique(tr, path)
                    if s2:
                        hits.append((tag, s2))
        if not hits and "/" not in path and ft is not None:
            cands = ft["by_base"].get(path, [])
            if len(cands) == 1:
                hits.append(("fen", cands[0]))
            else:
                # 裸名多命中＝不猜（判例＝app.h 在 kernel/updater 两侧同名）
                return "ok", [], 1
        if not hits:
            return "miss", [], 0
        return "ok", hits, 0

    docs = [
        f
        for f in git(fen, "ls-tree", "-r", "--name-only", pin).stdout.splitlines()
        if f.endswith(".md") and not f.startswith(SKIP_DOC_PREFIX)
    ]
    counts = dict.fromkeys(
        ("checked", "pinned", "in-tree", "bare", "cmake-entry", "cross", "shorthand",
         "ambig", "ambig-bare", "shadow", "cross-skip", "unresolved"), 0
    )
    hard: list[str] = []
    cross: list[str] = []
    shadow: list[str] = []
    unresolved: list[str] = []
    for doc in docs:
        for lineno, line in enumerate(
            (fen / doc).read_text(errors="replace").splitlines(), 1
        ):
            for m in ANCHOR.finditer(line):
                path, rev = m.group(1), m.group(2)
                a, b = int(m.group(3)), int(m.group(4) or m.group(3))
                counts["checked"] += 1
                if rev:
                    counts["pinned"] += 1
                if args.fen_only and path.split("/")[0] in SIBLING_REPOS and (
                    path.split("/")[0] not in roots
                ):
                    # 作者已用仓名前缀声明归属，本检出里没有那棵树＝不判、也不冒充断链
                    counts["cross-skip"] += 1
                    continue
                # 优先级：本仓精确 > 他仓精确（多命中只在「全都越界」时记 CROSS）>
                # 唯一后缀补全（本仓优先）> 断链。他仓命中永不顶掉本仓精确命中，
                # 只在「本仓越界而他仓界内」时降级成 SHADOW（判例＝generated/command_registry.gen.cpp）。
                state, hits, ambig = resolve(path, rev)
                counts["ambig-bare"] += ambig
                if state == "badrev":
                    hard.append(f"BAD-REV {doc}:{lineno} `{path}@{rev}:{a}-{b}`")
                    continue
                if state == "miss":
                    if args.fen_only:
                        counts["unresolved"] += 1
                        unresolved.append(f"UNRESOLVED {doc}:{lineno} `{path}{('@' + rev) if rev else ''}:{a}-{b}`")
                        continue
                    hard.append(f"NO-SUCH-PATH {doc}:{lineno} `{path}:{a}-{b}`")
                    continue
                if not hits:
                    continue
                # 条目线判据读的是**同棵树**的 CMakeLists（钉 84ff572 时条目在 :406，现树在 :408）
                entry_rev = rev or pin
                fen_rel = next((r for t, r in hits if t == "fen"), None)
                name = pathlib.Path(fen_rel if fen_rel else path).name
                tr = tree("fen", entry_rev) or {"entries": {}}
                if a in tr["entries"].get(name, set()) or (
                    fen_rel and a in tr["entries"].get(pathlib.Path(fen_rel).name, set())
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
                    n = lines(tag, rel, entry_rev)
                    if n is None:
                        hard.append(f"MISSING-FILE {doc}:{lineno} `{path}` -> {rel}")
                    elif b > n:
                        alt = None
                        for t_ in roots:
                            if t_ == "fen":
                                continue
                            tr2 = tree(t_, rev or "HEAD")
                            if tr2 is None:
                                continue
                            r = (
                                path
                                if path in tr2["files"]
                                else (suffix_unique(tr2, path) if "/" in path else None)
                            )
                            ln = lines(t_, r, rev or "HEAD") if r else None
                            if r and (ln or 0) >= b:
                                alt = (t_, r, ln)
                                break
                        if alt:
                            counts["shadow"] += 1
                            shadow.append(
                                f"{doc}:{lineno} `{path}@{rev or ''}:{a}-{b}` 本仓 {rel} len={n} 越界，"
                                f"他仓 {alt[0]}:{alt[1]} len={alt[2]} 界内"
                            )
                        else:
                            hard.append(
                                f"OUT-OF-RANGE {doc}:{lineno} {rel}@{entry_rev}:{a}-{b} len={n}"
                            )
                else:
                    lens = [(t_, r, lines(t_, r, rev or "HEAD")) for t_, r in others]
                    if all(x[2] is not None and b > x[2] for x in lens):
                        t_, r, n = lens[0]
                        cross.append(
                            f"OUT-OF-RANGE {doc}:{lineno} {t_}:{r}@{rev or 'HEAD'}:{a}-{b} len={n}"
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
    for x in unresolved[:20]:
        print(f"  [UNRESOLVED] {x}")
    if len(unresolved) > 20:
        print(f"  [UNRESOLVED] …共 {len(unresolved)} 条（未声明归属的裸路径，CI 面不判）")
    if args.strict and (hard or (args.gate_cross and cross)):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
