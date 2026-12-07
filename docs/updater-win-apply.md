# Windows 更新落地校验设计（fenestra#17 / DOGFOODING 残差⑧）

> 状态：**设计稿，待批准**（先设计后实现；本文件批准前不动代码）。
> 来源：[fenestra#17](https://github.com/LinYuwei82/fenestra/issues/17)，行号锚点已对 fenestra main `a2aec74` 与 mdpad main `185b3e3` 复核。
> 行文与阶段拆解体例对齐 `docs/external-events.md`。
> **2026-12-07 读法勘正（不改写正文）**：本文件的 `updater/…` 路径、`check_now` 编排、`NsisOptions` 三字段形态与全部行号锚点属 **v1 原件**，该原件已整体归档为 `updater-back/`（门 `FENESTRA_ENABLE_UPDATER_BACK`，源码与用例原样保留⇒本文行号请按 `updater-back/` 一侧同构文件读）。清单侧「`manifest-windows` 平台包」已随 v2 重建改为**单份多产物** `manifest-feed.json`（`files[]` 里 Windows 安装器条目，见 `docs/updater-v2-rebuild-plan.md`）。本文件的设计结论本身不变：v2 的 NSIS 策略仍走「静默执行＋装后 `version_probe` 回读＋失败保留待装标记」，且 v2 **没有**单参 `apply_update()` 自动派发可弃（裁决 A：删代码而非留后门）。

## 1. 目标与边界

**目标**：堵死 Windows `update_apply` 的「假成功」链路——安装器经 cmd.exe 被系统关联程序打开返回 0、NSIS 内部失败退 0、落地后无任何结果校验，最坏走到 `release_single_instance + relaunch` 旧版本原地重启、用户零提示。

**设计口径一句话**：执行真进程化（默认路径 `CreateProcessW`，杜绝 shell 关联打开）＋ 装后校验为准（存在性＋版本回读，校验不过＝失败，编排层不进 relaunch）。

**边界（不做）**：

- 不改 macOS / Linux 策略（`swap_app_bundle`、`replace_appimage` 维持现状；`std::system` 只在 Apple 路径的 `ditto` 保留，非本次缺陷本体）。
- 不改防重放游标语义（§5 裁决：check 时提交维持「见过」口径）。
- 不做安装器对运行中主 exe 的文件锁处理（属 NSIS 打包脚本域，见 §6 拆分）。
- 不改 `relaunch`（`apply.cpp:433-468` 已是 `CreateProcessW`＋`ExitProcess`，含 #25 引号教训的 `quote_windows_arg`，直接复用其工具层）。

## 2. 现状盘点（证据，main `a2aec74`）

| 事实 | 锚点 |
| ---- | ---- |
| `NsisStrategy::apply`：runner 为空时默认路径 `std::system("<pkg> <silent_args>")` 经 cmd.exe；rc==0 即返回，**零结果校验** | `updater/src/apply.cpp:268-288`（`std::system` 在 :283） |
| 非 Windows 且未注入 runner → `ApplyUnsupported`（即默认路径生产可用面仅 Windows） | `apply.cpp:273-277` |
| `NsisOptions` 只有 `silent_args / installed_path / runner` 三字段；`installed_path` 为空时返回**安装包自身路径** | `updater/include/fns/updater/apply.h:34-42` |
| Windows 无 zip 解包路径：`ditto` 只在 `__APPLE__`；`replace_tree` 要求 package 是目录 | `apply.cpp:177-234`（ditto :194）、`apply.cpp:126-131` |
| 防重放游标在 `check_now` 第六步「新序号推进即提交」，先于下载/安装 | `updater/src/updater.cpp@654efc2:311-320` |
| mdpad Win 分支已接 `make_nsis_strategy(silent_args="/S")`，**未配 `installed_path`** | mdpad `src/commands.cpp:325-331`（issue 正文记 :313-316 系旧锚，已修正） |
| 既有契约测试：注入 runner 捕获命令串、rc=7→IoError、非 Win 无 runner→ApplyUnsupported | `updater/tests/apply_test.cpp:244-281` |
| 错误码表现有 `IoError / ApplyUnsupported / Cancelled`，无一表达「包不可执行」或「装后校验失败」 | `updater/include/fns/updater/error.h:9-32` |
| 生产清单仍为 0.3.1 / macOS zip（2026-12-04 live 复核）；Windows 无更新包，链路预留 | DOGFOODING 残差⑧；`scripts/gen_release_manifest.py` |

## 3. 方案一：执行真进程化（默认路径）

`NsisStrategy::apply` 在 **Windows 且未注入 `runner`** 时不再走 `std::system`，改为：

1. **执行前确定性拒绝**（新增 `detail::is_pe_executable(path)`，纯文件字节解析、跨平台可单测）：
   - 扩展名非 `.exe`（大小写不敏感）→ `UpdateError::NotExecutable`；（**2026-12-05 #23 已放宽**：此硬门废除，PE 字节为准、扩展不符仅 warn，见 §11）
   - 读文件头：`MZ`（e_lfanew 合法）＋ `PE\0\0` 签名，Machine 接受 AMD64/ARM64/I386 → 否则 `NotExecutable`。
   - 该判定与 `UpdateError` 的 `error_detail` 配套（面向排查：「包不是可执行安装器（PE 判定失败），疑似平台错配」），与泛 `IoError` 明确区分——issue 要求的「mac zip 投喂不得假成功」由此确定性拦截（zip 头 `PK\x03\x04` 非 PE）。
2. **`CreateProcessW` 同步执行**：命令行 `quote_windows_arg(package) + " " + utf8_to_wide(silent_args)`（复用 `apply.cpp:392-430` 既有宽字符引号工具，#25 教训口径）；`WaitForSingleObject` 等进程退出，`GetExitCodeProcess` 取真退出码。
   - 启动失败：`ERROR_BAD_EXE_FORMAT`/`ERROR_NOT_SUPPORTED_16BIT_APPLICATION` 类 → `NotExecutable`；其余 Win32 错误 → `IoError`。
   - 等待挂死：默认无限等（`NsisOptions` 预留 `std::chrono::milliseconds wait_timeout{}`，0＝INFINITE）；挂死逃生口维持应用层命令超时/取消（mdpad `update_apply` 600s＋interactive 口径，fenestra#6 §13）。
3. **`runner` 注入缝语义不变**：签名仍是 `int(const std::string& command)`（命令串仍由窄 `quote_arg` 拼接），测试与自管理应用可继续接管执行；**PE 判定与 `CreateProcessW` 只约束默认执行路径**（注入即视为调用方自证执行可信）。

非 Windows 未注入 runner 的行为维持 `ApplyUnsupported`（`apply.cpp:273-277` 不变）。

## 4. 方案二：安装结果校验（校验为准，全路径生效）

### 4.1 契约扩展

```cpp
struct NsisOptions {
    std::string silent_args = "/S";
    std::filesystem::path installed_path;   // 语义收紧：Windows 默认执行路径的校验目标，必填才可能判成功
    std::filesystem::path installed_exe;    // 版本回读目标；空 = installed_path 自身（须是 exe 文件）
    std::string expected_version;           // 规范三段串（应用层传 format(info.version)）；空 = 仅存在性校验
    std::function<int(const std::string& command)> runner;              // 既有缝，不变
    std::function<std::expected<std::string, UpdateError>(
        const std::filesystem::path& exe)> version_probe;               // 新增缝：测试注入版本回读
};
```

### 4.2 apply 时序（rc==0 之后强制过闸）

```
执行（runner 或 CreateProcessW）──rc≠0──→ IoError（既有语义，不进入校验）
   │rc==0
   ▼
M-A installed_path 非空？ ──否──→ ApplyVerifyFailed（error_detail：未配置校验目标，拒绝无条件判成功）
   ▼
M-B installed_path 存在？ ──否──→ ApplyVerifyFailed（"安装器退 0 但未落地"）
   ▼
M-C expected_version 为空？ ──是──→ 成功，返回 installed_path
   ▼
M-D 版本回读（version_probe 注入 ?? 默认 probe）读不到 ──→ ApplyVerifyFailed
   ▼
M-E 回读版本 == expected_version？ ──否──→ ApplyVerifyFailed
   ▼
成功，返回 installed_path
```

- **默认 probe（仅 Windows 可实现）**：`VerQueryValueW\VS_VERSION_INFO` 取 `FileVersion`，与 `expected_version` 逐字段对齐 `parse_version` 语义比较（不是字符串等值——沿用 #28 口径，`1.0.2` 与 `1.2` 类规范化差异不误杀；`FileVersion` 恰三段解析失败按读不到处理）。非 Windows 未注入 probe 且 `expected_version` 非空 → `ApplyVerifyFailed`（跨平台构建不会误通过；契约测试在 mac/Linux 注入 probe 桩跑全矩阵）。
- **M-A 必填口径是本设计的关键收紧**：`installed_path` 为空时返回安装包自身路径的旧语义**废除**（README:627、api.md:711 同步面见 §9）。默认执行路径「零校验即成功」在结构上不再可达；注入 runner 的测试同样过 M-A/M-B——这正是「rc=0 但未落地必红」的实现（既有 `apply_test.cpp:244` 成功用例需按新契约补 fixture）。
- **校验失败后的编排层行为**：`apply_update` 返回错误 → mdpad `update_apply` 走既有失败分支返回 `{ok:false, stage, error}`，**不 `release_single_instance`、不 relaunch**，应用以旧版继续运行，用户可见提示。安装器已写一半的状态不回滚（框架无法预知安装器事务性；NSIS 重跑幂等，重试链路见 §5）——「回滚路径」设计口径即**保持旧进程＋明示失败＋可重试**，不做伪回滚。

### 4.3 错误码新增（`error.h`）

| 新码 | `to_string` | 语义 |
| ---- | ---- | ---- |
| `UpdateError::NotExecutable` | `"not executable"` | 包不是可执行安装器（PE 判定失败；#23 后扩展名不参与判定）或系统拒绝按可执行映像启动 |
| `UpdateError::ApplyVerifyFailed` | `"apply verify failed"` | 安装器退出 0 但装后校验不过（未落地/版本不符/未配置校验目标） |

`error_detail` 两条均给修复动作指引（平台错配核对清单 channel 包平台；校验失败提示手动重试）。旧调用方对 `IoError` 的宽泛兜底不受破坏（新码只增不改）。

## 5. 防重放游标「见过≠装上」：裁决＝不随修调整

游标在 `check_now` 提交（`updater.cpp:311-320`）的目的是**发布序号单调与同一序号发布内容一致性**，不承担「已安装」事实。假成功的根治在 §4 校验闸门；apply 失败后用户重试时：同序号＋同版本走「等值重复幂等放行」（:304-309），链路可再走 check→download→apply，无永久阻塞。若把提交推迟到装后，反而制造「安装失败可回退接受旧 seq 重放」的防重放破口。**结论：游标语义维持现状，文档明示「游标＝见过，成功与否以 apply 校验为准」。**

## 6. Windows 更新包产出（issue 修法第 3 项）：建议拆分另立子账

NSIS 安装脚本、`/D=` 安装目录约定、`manifest-windows` 平台包对齐属**发布域**（mdpad 发布链＋fenestra release.yml），且当前生产清单只有 macOS zip——#17 的框架侧修复不应被发布链自动化阻塞。拆分建议：

- **本账内**：用**本地手搓一个真实 NSIS 包**（makensis，含版本资源）满足 §8 真机判据；框架契约与测试全闭合。
- **另立子账（待批准后建）**：「发布链产出 Windows 更新包并对齐 manifest-windows」——含 CI 产物、签名（`sign_windows.ps1` 已有）、清单平台字段；mdpad 打包脚本与 `installed_exe`/`expected_version` 接线在 mdpad 仓对应入账。

## 7. 阶段拆解（实施 WP，批准后执行）

| WP | 内容 | 仓 | 验收 |
| --- | ---- | -- | ---- |
| WP1 | `NotExecutable`/`ApplyVerifyFailed` 错误码＋`is_pe_executable`（跨平台单测：真 PE 合成 fixture、zip 头、截断 MZ）＋Win 默认路径 `CreateProcessW` 化 | fenestra | 全平台编译＋ctest 绿；Windows 上 zip 包 → `NotExecutable` |
| WP2 | `NsisOptions` 契约收紧（M-A~M-E 闸门）＋默认 `VerQueryValueW` probe＋`apply_test` 按新契约重写场景矩阵 | fenestra | §8 自动验证矩阵全绿＋变异验证过 |
| WP3 | mdpad 消费接线：`make_platform_strategy` Win 分支配 `installed_path / installed_exe / expected_version`（`format(info.version)`）；DOGFOODING 残差⑧ dated-复核＋指针回填销账 | mdpad | ctest 77 基线不回归；文档收口 |
| WP4 | Windows 真机（H255）全链路验收 | 两仓 | §8 真机判据；验证分档如实 |
| 尾 | 文档同步 §9（可与 WP2/WP3 并笔） | fenestra/mdpad | 口径一致、无残留 `std::system` 描述 |

## 8. 测试与判据

**自动验证（三平台 CI 可跑）**——注入 runner ＋ `version_probe` 桩的契约矩阵：

1. rc=0、`installed_path` 未落地 → `ApplyVerifyFailed`（假成功必红，即 issue 变异母题）；
2. rc=0、已落地、probe 版本不符 → `ApplyVerifyFailed`；
3. rc=0、已落地、probe 读失败 → `ApplyVerifyFailed`；
4. rc=0、已落地、版本相符 → 成功且返回 `installed_path`；
5. `expected_version` 空 → 仅存在性判定，probe 调用计数为 0；
6. `installed_path` 空 → `ApplyVerifyFailed`（不再返回包路径）；
7. rc≠0 → `IoError`，且 probe/校验计数为 0（闸门顺序断言）；
8. `is_pe_executable`：合成最小 PE（MZ＋PE\0\0＋Machine）→ true；`PK\x03\x04` 假 .exe、截断头、空文件 → false（跨平台文件字节判定，不依赖 Win32 API）；
9. 非 Windows 未注入 runner → `ApplyUnsupported`（既有断言维持）。

**变异验证（临时改码必红，不入库）**：摘除 M-B（存在性）→ 场景 1 红；摘除 M-E（版本比对）→ 场景 2 红；把默认执行改回 `std::system` 的等价绕过 → Win 侧 zip 场景红（真机断言兜底）。手法沿用 updater 既有契约测试＋变异验证先例。

**真机验证（H255，Win200 环境可用则并跑）**：

- 本地 makensis 真实包（带版本资源）全链路 `update_check → download → apply → relaunch`：版本实际翻正＋安装器落地记录核对；
- 同一 client 投喂 mac zip 清单：apply 返回 `NotExecutable`，**无关联程序弹窗、无 relaunch**；
- 装一半失败的包（版本资源不符）：`ApplyVerifyFailed`＋旧进程继续＋可重试（§5 链路）。

**验证分档**：WP1/WP2 完成记「已自动验证」；§8 真机段落过才允许残差⑧销账标「真机验证」；未做项如实留档，不写全绿。

## 9. 文档同步面

| 文件 | 改动 |
| ---- | ---- |
| `README.md:627,642` | NSIS 描述从「静默执行安装器」改为「真进程执行＋装后校验为准」口径 |
| `docs/api.md:711` | `apply.h` 行补 `NsisOptions` 新字段与两枚错误码 |
| `docs/external-events.md` | §13.2 附近补装后校验时点（校验失败＝未进入让位/relaunch）；如需 Phase C 增量按 §13 体例续节 |
| `apply.h` 头注释 | `installed_path` 空值旧语义（返回包路径）标注移除 |
| mdpad `DOGFOODING.md` 残差⑧（:244 区域）/ #18 | WP3 指针回填销账，不重复正文 |

## 10. 待裁决问题（批准本稿时一并裁定）

1. **错误码命名**：`NotExecutable` + `ApplyVerifyFailed` 两码方案（§4.3）是否认可，或希望合并为单码＋detail 分流。
2. **M-A 必填收紧**：`installed_path` 为空一律 `ApplyVerifyFailed`（含注入 runner 的存量调用方）——破坏性口径是否接受，还是仅默认执行路径强制。
3. **§6 拆分**：Windows 包产出（CI NSIS＋manifest-windows）另立子账、#17 用本地手搓包验收真机判据——是否同意。
4. **等待超时**：默认 INFINITE（应用层超时兜底）vs 框架侧默认 10 分钟。
5. **`silent_args` 原样透传**（不逐参数重引号，`/D=C:\Program Files\...` 由调用方自行加引号）：维持现状还是升级为参数数组。

## 11. #23 放宽轮（dated 2026-12-05，fenestra#23 修法①，本节为准）

- **判定序翻正**：`run_silent_installer` 改为 **PE 字节为准**——`is_pe_executable` 未过 → `NotExecutable`（起进程前确定性拒绝，§3.1 第 2 条语义不动）；字节过关而缓存名扩展非 `.exe` → 仅 stderr warn 行（`fns_updater: warn: installer cache name lacks .exe extension …`），不再拒绝。§3.1 第 1 条「扩展名硬门」自本日起作废（原文保留作历史口径）。
- **动机**：`download_now(info, dest)` 的 `dest` 由调用方任选，扩展名硬门把「本地缓存名」升格为未声明合同项；mdpad Win200 应用级 apply 首跑实证陷阱（合法 `.exe` 包下载完整、缓存名 `pkg.zip` → 起进程前即 `NotExecutable`）。mdpad 侧已按 `pkg.exe` 命名承接（两仓解耦，不回退）。
- **不动面**：URL 扩展门／`allow_zip` 语义完全不变（WP4 场景②「zip 拒绝」判据不受影响）；`runner` 注入缝语义不变；193（`ERROR_BAD_EXE_FORMAT`）同族映射保留——合成 PE 字节过判定但映像不完整时起进程仍归 `NotExecutable`。
- **测试档**：`pe_detect_test.cpp` 重构拒绝用例（zip 字节＋.exe 名 → 字节门确定性拒绝；txt＋合成 PE → 字节门放行后交 OS 映像校验，**Win200 实测归 `IoError` 而非 193 族**，契约只钉「绝不假成功」）＋新增成功链用例（真 `cmd.exe` 字节复制为 `pkg.zip`＋`/c exit` → 退出码 0，**Win200 真机实测 PASS**＋warn 行如设计出现）。**对 #23 前代码成功链用例必红**＝红绿配对；变异注记如实：摘 `is_pe_executable` 门后 zip 字节走 CreateProcessW 仍得同族拒绝，CI 合成场景不红——字节门的价值＝起进程前确定性拒绝（不触进程、不依赖 OS 映像校验），真拒绝面见 H255 场景②原件判据。
- **平台档**＝Windows CI 实跑（`_WIN32` 分支本机 mac 不编译，按包含顺序与窄化自查已过）；文档回写＝本稿 §3.1/§4.3 行内注＋本节；`api.md` 无该错误行不涉及。

> **2026-12-06 勘误（翻根）**：本稿写作时根 `README.md` 即中文全册手册；现根 `README.md` 为英文落地页（提交 `5a1cca3`），
> 手册在 `README.zh-cn.md`。本稿内不带行号的 `README` 引用按此理解；带行号的锚按两段位移换算（684 行逐行实测）：原行号 ≤ 396 → 现文 = 原 − 10（手册头部英文摘要块删除所致）；原行号 ≥ 397 → 现文 = 原 − 8（#10 WP-F 在「发布与代码签名」章追加 2 行）。
> 旧第 17 行起逐行对齐，684 行仅 3 处不符＝被改写的「文档」英文入口行、旧 447 行（#10 WP-F 重写）与旧 695 行（许可笔 Apache-2.0→MIT）。个别锚在翻根前已随手册正文增长而漂移，引用前回 `README.zh-cn.md` 现文核对。
> 历史段落不改写，仅本条追加。
> 本稿 `README:627`、`README.md:627,642` 两处锚的现位：NSIS「静默执行安装器」口径在 `README.zh-cn.md:649`、`:667`；
> 原行号 627/642 在翻根前的根 README 里已落在空行与无关代码行上（实测），勿按原号直接取文。

> **dated 锚点校正（2026-12-08 00:05 · 主线）**：`:29` 的 `updater/src/updater.cpp@654efc2:311-320`（防重放游标）现应读作 `updater-back/src/updater.cpp:311-320`＝v1 搬家留下的「号对、树错」；v2 同名件 166 行。详见 `docs/updater-electron-comparison.md` §12 末段 dated 块，本稿正文不改写。
