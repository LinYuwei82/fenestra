#!/usr/bin/env python3
"""check_cmake_capture_channel.py 的契约回归测试（stdlib unittest，无 pytest 依赖）。

契约＝缺陷 D6 的判据面（docs/catchup-release-chain.md §12）：Windows 上
execute_process 的 OUTPUT_VARIABLE 按系统 ANSI 码页转码，故「管道捕获值 ＋ 非 ASCII
比较判据」必须被拦；文件通道（OUTPUT_FILE＋file(READ)）与纯 ASCII 比较必须放行——
否则门会把自己的修法判成红（永假门）或把无害用例判成红（误伤）。
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check_cmake_capture_channel as gate  # noqa: E402

BAD_PIPE = """\
execute_process(COMMAND py x.py OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
if(NOT out MATCHES "latest.yml 核对一致")
  message(FATAL_ERROR "缺判据: ${out}")
endif()
"""
GOOD_FILE = """\
execute_process(COMMAND py x.py OUTPUT_FILE "${OUT}/.cap-out" RESULT_VARIABLE rc)
file(READ "${OUT}/.cap-out" out)
if(NOT out MATCHES "latest.yml 核对一致")
  message(FATAL_ERROR "缺判据: ${out}")
endif()
"""
ASCII_PIPE = """\
execute_process(COMMAND ${CMAKE_COMMAND} -E md5sum f OUTPUT_VARIABLE sum RESULT_VARIABLE rc)
if(NOT sum STREQUAL "d41d8cd98f00b204e9800998ecf8427e")
  message(FATAL_ERROR "hash mismatch")
endif()
"""
ALIASED = """\
execute_process(COMMAND py x.py OUTPUT_VARIABLE raw)
set(shown "${raw}")
if(shown STREQUAL "核对一致")
  message(FATAL_ERROR "x")
endif()
"""
ERR_VAR = """\
execute_process(COMMAND tool OUTPUT_VARIABLE o ERROR_VARIABLE e)
if(e MATCHES "拒绝签署")
  message(STATUS "ok")
endif()
"""


class GateTest(unittest.TestCase):
    def scan_text(self, text: str, name: str = "case.cmake", subdir: str = "scripts") -> list[str]:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            target = root / subdir
            target.mkdir(parents=True)
            (target / name).write_text(text, encoding="utf-8")
            return gate.scan(root)

    def test_pipe_capture_with_nonascii_match_is_red(self) -> None:
        hits = self.scan_text(BAD_PIPE)
        self.assertEqual(len(hits), 1, hits)
        # 点名到判据行（第 2 行），不是整文件计数。
        self.assertIn("case.cmake:2", hits[0])

    def test_file_channel_passes(self) -> None:
        # 本仓修法＝文件通道；门若把修法本身判红则永不可满足。
        self.assertEqual(self.scan_text(GOOD_FILE), [])

    def test_ascii_comparison_passes(self) -> None:
        # md5sum 这类纯 ASCII 比较走管道无害（test_cli_release_exec.cmake 现存两处）。
        self.assertEqual(self.scan_text(ASCII_PIPE), [])

    def test_alias_hop_is_caught(self) -> None:
        self.assertEqual(len(self.scan_text(ALIASED)), 1, "转手一次后比较也必须拦")

    def test_error_variable_also_captured(self) -> None:
        self.assertEqual(len(self.scan_text(ERR_VAR)), 1, "ERROR_VARIABLE 同属管道通道")

    def test_build_dirs_exempt(self) -> None:
        self.assertEqual(self.scan_text(BAD_PIPE, subdir="build-x"), [])

    def test_repository_is_green(self) -> None:
        # 现网状态锚：harness 已全部改走文件通道（2210273）。
        self.assertEqual(gate.scan(HERE.parent), [])


if __name__ == "__main__":
    unittest.main()
