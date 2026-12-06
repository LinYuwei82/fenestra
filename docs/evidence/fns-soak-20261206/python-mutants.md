# 归档门件的三枚变异探针原文（#12 长跑半边 · 趋势门非恒绿证据）

- 时间：2026-12-06T07:2xZ（UTC，本机 macOS/arm64）
- 被测件：`scripts/soak_history.py`（工作树版本，md5 `9ebd0a9ac4772fc770508285f076ead5`，含
  `slots` 退出趋势比较集这一笔根修）＋ `scripts/test_soak_history.py`（13 例）
-  runner：`/tmp/fns-L5-pymutant.sh`（纯 stdlib＋shell，无第三方依赖）。每枚探针四步：
  **字面替换命中数必须 ==1** → 回读新串所在行 → `python3 scripts/test_soak_history.py` 取判定行
  → 还原副本并复算 md5 ＋重跑套件。三门四判据齐：刀落上／无残留改动／红因命中点名用例／还原后全绿。
- 结论：三枚各自只让**点名那一条**用例变红（`FAILED (failures=1)`，其余 12 条不受影响），
  还原后均为 `Ran 13 tests` + `OK`，收尾文件 md5 与原始一致 ⇒ 趋势门的三条关键契约不是恒绿断言。

=== 探针 1 NA 折算成 0 ===
改动：            absent.append(name)
            continue   →               absent.append(name)
            metrics[name] = 0.0
            continue
命中数（必须=1）：1
落刀回读（新串所在行）：
88:                    continue
101:            continue
107:                    continue
114:                    continue
117:                    continue
124:            continue
128:                    continue
131:            continue
148:            absent.append(name)
149:            metrics[name] = 0.0
150:            continue
153:            continue
167:            continue
171:            continue
263:            continue
变异后用例输出（只取判定行）：
FAIL: test_na_channel_never_becomes_zero (__main__.SoakHistoryTest.test_na_channel_never_becomes_zero)
Ran 13 tests in 0.509s
FAILED (failures=1)
还原后 md5：9ebd0a9ac4772fc770508285f076ead5（原始 9ebd0a9ac4772fc770508285f076ead5）
还原后复算：Ran 13 tests in 0.472s
OK

=== 探针 2 harness_fail 判式 ===
改动：harness_fail = verdict == "fail"   →   harness_fail = verdict == "fail_never"
命中数（必须=1）：1
落刀回读（新串所在行）：
309:    harness_fail = verdict == "fail_never"
变异后用例输出（只取判定行）：
FAIL: test_harness_fail_is_hard_red (__main__.SoakHistoryTest.test_harness_fail_is_hard_red)
Ran 13 tests in 0.487s
FAILED (failures=1)
还原后 md5：9ebd0a9ac4772fc770508285f076ead5（原始 9ebd0a9ac4772fc770508285f076ead5）
还原后复算：Ran 13 tests in 0.567s
OK

=== 探针 3 MIN_TREND_SAMPLES ===
改动：MIN_TREND_SAMPLES = 5   →   MIN_TREND_SAMPLES = 1
命中数（必须=1）：1
落刀回读（新串所在行）：
64:MIN_TREND_SAMPLES = 1
变异后用例输出（只取判定行）：
FAIL: test_few_history_samples_warn_only (__main__.SoakHistoryTest.test_few_history_samples_warn_only)
Ran 13 tests in 0.502s
FAILED (failures=1)
还原后 md5：9ebd0a9ac4772fc770508285f076ead5（原始 9ebd0a9ac4772fc770508285f076ead5）
还原后复算：Ran 13 tests in 0.543s
OK

=== 收尾 ===
文件 md5：9ebd0a9ac4772fc770508285f076ead5  原始：9ebd0a9ac4772fc770508285f076ead5
与还原件一致：yes
