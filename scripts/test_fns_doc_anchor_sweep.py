#!/usr/bin/env python3
"""fns_doc_anchor_sweep.py 的契约回归测试（stdlib unittest，无 pytest 依赖）。

契约＝钉树书写形 `path@rev:line` **不是逃逸口**，以及「路径清单与行号只认树、不认工作区」：
文档里的历史锚一旦钉树，工具必须改用被钉那棵树的文件清单、行长与 CMakeLists 条目线；
若某处退化成读 HEAD 或读工作区，门会把合法的钉树锚判成红（误伤）或把死锚判成绿（永假门）。
fixture 自建两棵树：c1＝件 3 行／条目在 CMakeLists:5，c2(HEAD)＝同件 10 行／条目在 :3
（两处都相反＝任何「树选错」都必落在某条断言上）。兄弟仓面用临时父目录下的 `mdpad/` 现造。
"""

from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOL = Path(__file__).resolve().parent / "fns_doc_anchor_sweep.py"


def run_git(cwd: Path, *args: str) -> str:
    r = subprocess.run(
        ["git", "-c", "user.name=t", "-c", "user.email=t@t.invalid", "-c", "commit.gpgsign=false",
         *args],
        cwd=str(cwd), capture_output=True, text=True, check=True,
    )
    return r.stdout


class SweepContract(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="fns-anchor-sweep-"))
        (self.tmp / "scripts").mkdir()
        (self.tmp / "src").mkdir()
        (self.tmp / "docs").mkdir()
        shutil.copy(TOOL, self.tmp / "scripts" / "fns_doc_anchor_sweep.py")
        self.doc = self.tmp / "docs" / "probe.md"
        run_git(self.tmp, "init", "-q")
        # 条目行＝第 5 行（列表式、无尾括号＝与真仓同形）
        self.write(3, ("cmake_minimum_required(VERSION 3.20)", "project(d)", "# entries",
                       "add_library(fns_files", "    src/a.cpp", ")"))
        run_git(self.tmp, "add", "-A")
        run_git(self.tmp, "commit", "-qm", "c1")
        self.c1 = run_git(self.tmp, "rev-parse", "--short", "HEAD").strip()
        # c2＝同件变厚且条目线挪走：与 c1 两处判据互为反证
        self.write(10, ("cmake_minimum_required(VERSION 3.20)", "# moved", "    src/a.cpp"))
        run_git(self.tmp, "add", "-A")
        run_git(self.tmp, "commit", "-qm", "c2")
        self.c2 = run_git(self.tmp, "rev-parse", "--short", "HEAD").strip()

    def tearDown(self) -> None:
        shutil.rmtree(self.tmp, ignore_errors=True)

    def write(self, n_src: int, cmakelists: tuple[str, ...]) -> None:
        (self.tmp / "src" / "a.cpp").write_text(
            "".join(f"line{i}\n" for i in range(1, n_src + 1)), encoding="utf-8")
        (self.tmp / "CMakeLists.txt").write_text("\n".join(cmakelists) + "\n", encoding="utf-8")

    def probe(self, *lines: str, fen_only: bool = False) -> tuple[int, str]:
        """写探针文档并入库（工具的文档清单来自 `ls-tree pin`，未入库的 .md 不在扫描面）。"""
        self.doc.write_text("# probe\n" + "\n".join(lines) + "\n", encoding="utf-8")
        run_git(self.tmp, "add", "docs/probe.md")
        run_git(self.tmp, "commit", "-qm", "probe", "--allow-empty")
        argv = [sys.executable, str(self.tmp / "scripts" / "fns_doc_anchor_sweep.py"), "--strict"]
        if fen_only:
            argv.append("--fen-only")
        r = subprocess.run(argv, cwd=str(self.tmp), capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    def test_clean_anchor_passes(self) -> None:
        """反向锚：界内且无钉的树必 rc=0＝门不是永假红。"""
        rc, out = self.probe("`src/a.cpp:1-6`")
        self.assertEqual(rc, 0, out)
        self.assertIn("HARD=0", out)

    def test_pinned_old_tree_passes(self) -> None:
        """c1 树里 a.cpp 只有 3 行：`:1-3` 合法，且必须计入 pinned。"""
        rc, out = self.probe(f"`src/a.cpp@{self.c1}:1-3`")
        self.assertEqual(rc, 0, out)
        self.assertIn("pinned=1", out)

    def test_pinned_out_of_range_is_red(self) -> None:
        """钉树不豁免越界：:4 在 3 行的 c1 树里仍越界，也不是 c1 的条目线（条目在 :5）。"""
        rc, out = self.probe(f"`src/a.cpp@{self.c1}:4`")
        self.assertEqual(rc, 1, out)
        self.assertTrue([l for l in out.splitlines() if "OUT-OF-RANGE" in l], out)

    def test_unpinned_out_of_range_is_red(self) -> None:
        rc, out = self.probe("`src/a.cpp:12`")
        self.assertEqual(rc, 1, out)
        self.assertTrue([l for l in out.splitlines() if "OUT-OF-RANGE" in l], out)

    def test_cmake_entry_read_from_pinned_tree(self) -> None:
        """条目线判据必读**被钉那棵树**的 CMakeLists：:5 只在 c1 里是条目线（HEAD 在 :3，
        而 c1 的 a.cpp 只 3 行）——若错读 HEAD 的条目表，本锚会落回行长判定并红。"""
        rc, out = self.probe(f"`src/a.cpp@{self.c1}:5`")
        self.assertEqual(rc, 0, out)
        self.assertIn("cmake-entry=1", out)

    def test_bogus_rev_is_not_an_escape(self) -> None:
        rc, out = self.probe("`src/a.cpp@deadbeef01:2`")
        self.assertEqual(rc, 1, out)
        self.assertTrue([l for l in out.splitlines() if "BAD-REV" in l], out)

    def test_reads_tree_not_working_dir(self) -> None:
        """工作区里有未入库同名件、锚指向它必记断链＝清单只认树（并行会话脏树不可信）。"""
        ghost = self.tmp / "src" / "ghost.cpp"
        ghost.write_text("x\n", encoding="utf-8")
        try:
            rc, out = self.probe("`src/ghost.cpp:1`")
            self.assertEqual(rc, 1, out)
            self.assertTrue([l for l in out.splitlines() if "NO-SUCH-PATH" in l], out)
        finally:
            ghost.unlink()

    def test_repo_prefix_resolves_in_sibling(self) -> None:
        """带仓名前缀＝去兄弟仓根下解析（跨仓面），且不误报成断链。"""
        sib = self.tmp.parent / "mdpad"
        if sib.exists():
            self.skipTest(f"{sib} 已存在，不覆盖现场")
        (sib / "gen").mkdir(parents=True)
        (sib / "gen" / "registry.cpp").write_text(
            "".join(f"l{i}\n" for i in range(1, 301)), encoding="utf-8")
        try:
            run_git(sib, "init", "-q")
            run_git(sib, "add", "-A")
            run_git(sib, "commit", "-qm", "sib")
            rc, out = self.probe("`mdpad/gen/registry.cpp:250-260`")
            self.assertEqual(rc, 0, out)
            self.assertNotIn("NO-SUCH-PATH", out)
        finally:
            shutil.rmtree(sib, ignore_errors=True)

    def test_pinned_cross_repo_tree_passes(self) -> None:
        """钉的是**他仓**的树＝本仓必然解析不了，不得折成 BAD-REV
        （判例＝comparison 表里 mote@b1c2ece／xiaotu-inventory@6f7d1aa 三格首跑被误拦）。"""
        sib = self.tmp.parent / "relayup"
        if sib.exists():
            self.skipTest(f"{sib} 已存在，不覆盖现场")
        (sib / "gen").mkdir(parents=True)
        (sib / "gen" / "old.cpp").write_text(
            "".join(f"l{i}\n" for i in range(1, 301)), encoding="utf-8")
        try:
            run_git(sib, "init", "-q")
            run_git(sib, "add", "-A")
            run_git(sib, "commit", "-qm", "sib")
            sib_rev = run_git(sib, "rev-parse", "--short", "HEAD").strip()
            rc, out = self.probe(f"`relayup/gen/old.cpp@{sib_rev}:250-260`")
            self.assertEqual(rc, 0, out)
            self.assertNotIn("BAD-REV", out)
            self.assertIn("pinned=1", out)
        finally:
            shutil.rmtree(sib, ignore_errors=True)

    def test_fen_only_skips_declared_cross(self) -> None:
        """CI 口径：仓名前缀＝作者声明归属他仓。没有该检出时跳过，**不得**折成断链
        （否则 runner 上 8 格 `mote/…@b1c2ece` 类锚全红）。"""
        rc_full, out_full = self.probe("`mdpad/gen/gone.cpp:9`")
        self.assertEqual(rc_full, 1, out_full)
        self.assertTrue([l for l in out_full.splitlines() if "NO-SUCH-PATH" in l], out_full)
        rc, out = self.probe("`mdpad/gen/gone.cpp:9`", fen_only=True)
        self.assertEqual(rc, 0, out)
        self.assertIn("cross-skip=1", out)

    def test_fen_only_reports_bare_unknown_without_gating(self) -> None:
        """CI 口径：裸路径在本仓树里没有＝无从判定归属（本仓文档约 290 格裸他仓锚）
        －只记 UNRESOLVED、不进门；本地全量口径仍记 NO-SUCH-PATH。"""
        rc, out = self.probe("`shell/win/foreign.cpp:9`", fen_only=True)
        self.assertEqual(rc, 0, out)
        self.assertIn("unresolved=1", out)
        self.assertIn("HARD=0", out)
        rc2, out2 = self.probe("`shell/win/foreign.cpp:9`")
        self.assertEqual(rc2, 1, out2)

    def test_fen_only_still_gates_range_and_badrev(self) -> None:
        """CI 口径不放宽两类主判据：本仓锚越界与假 rev 仍必红。"""
        rc, out = self.probe("`src/a.cpp:12`", fen_only=True)
        self.assertEqual(rc, 1, out)
        self.assertIn("OUT-OF-RANGE", out)
        rc2, out2 = self.probe(f"`src/a.cpp@{self.c1}:4`", fen_only=True)
        self.assertEqual(rc2, 1, out2)
        self.assertIn("OUT-OF-RANGE", out2)

    def test_sibling_drift_is_cross_not_hard(self) -> None:
        """他仓锚越界＝CROSS 记账、不进门（本仓 CI 对他仓不负责）。"""
        sib = self.tmp.parent / "mote"
        if sib.exists():
            self.skipTest(f"{sib} 已存在，不覆盖现场")
        (sib / "shell").mkdir(parents=True)
        (sib / "shell" / "main.cpp").write_text("only\n", encoding="utf-8")
        try:
            run_git(sib, "init", "-q")
            run_git(sib, "add", "-A")
            run_git(sib, "commit", "-qm", "sib")
            rc, out = self.probe("`mote/shell/main.cpp:9`")
            self.assertEqual(rc, 0, out)
            self.assertIn("CROSS=1", out)
        finally:
            shutil.rmtree(sib, ignore_errors=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
