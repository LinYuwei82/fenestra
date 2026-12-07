# Windows 可移植性清单（v2 更新器与发布链）

dated 2026-12-07。真源＝本轮在中文 Windows 真机（GBK 码页）与 Debian13／macOS 上实测落地的
六类缺陷（编号沿用线 D 的 D1–D6），另加两类主线本轮钉出的打包／工作流面缺陷（D7 CPack 版本、D8 workflow 默认壳）。本清单只收**已被证伪过的写法**：
每条都给出「症状 → 根因 → 结构性修法 → 落点 → 怎么验」，不复述通用交叉编译常识。

平台口径：macOS／Linux／Windows 三侧同为 CI 一等公民；Windows 面区分
「CI windows-2022（CMake 3.31.6）」与「中文真机（chcp 936，CMake 4.4.4／4.5.0）」——
后者的码页与 CMake 版本差异是 D6 一类缺陷的唯一暴露面。

---

## 0. 先决条件：Windows 编译面必须真的被编过

**判据**：CI 的 `ci.yml`／`release.yml` windows job 日志里，被点名的源文件名必须出现。

本轮实测的反例结论：GitHub 顶端 `f683412` 的树里 `updater/src/pkg_sign.cpp` **不存在**
（`git cat-file -e` 报 ABSENT，`git show <sha>:CMakeLists.txt | grep pkg_sign` 零命中），
而该 sha 的 windows `build-pack` 只带 `-DFENESTRA_ENABLE_UPDATER=ON`（对那棵树是空选项），
日志里 `pkg_sign` 0 命中。⇒ 任何「CI 7/7 绿」的旧账都**不能**当作 v2 Windows 编译面的证据。
D1 能潜伏至今正是因为这条：本地 mac 绿＋CI 不编＝缺陷无人看见。

推论（等词轮的推送须知）：未推的落后笔第一次推上去时，windows 面是否真编到 v2，
要用「日志里出现该文件名＋该测试号」来判，不能只看 job success。

---

## D1 Windows SDK 成员名（`pgKnownCertificate` → `pgKnownSubject`）

- **症状**：真 MSVC 报 `C2039: "pgKnownCertificate" 不是 "WINTRUST_FILE_INFO" 的成员`；
  用 `/DpgKnownCertificate=...` 之类的规避旗标能让它编过，但那是把名字问题挪进构建参数。
- **根因**：`WINTRUST_FILE_INFO` 的公开成员叫 `pgKnownSubject`（CERT_CONTEXT 指针），
  文档口径的三件套是 `pgCert`／`pgChainContext`／`pgKnownSubject`。
- **修法**：改用真名（值仍 `nullptr`＝不预置已知主体），一处改完无需任何规避位。
- **落点**：`updater/src/pkg_sign.cpp:61`。
- **怎么验**：仓内自带的五点锚脚本口径——`cl /nologo /c /std:c++latest /EHsc /utf-8 /W4 /WX /permissive-`
  下旧文件红在 `:57`、新文件 RC=0；H255 真机在**无旗标** `cmake configure＋build` 下同样通过
  （`CFG_RC=0`／`BUILD_RC=0`，`manifest`／`pkg_sign` ctest Passed）。

## D2 raw 字面量里的 `\uD83D`（MSVC C3850）

- **症状**：MSVC 对 raw string 内的 `\uD83D\uDE00` 判 `C3850`（通用字符名规则不吃孤立
  surrogate escape）；clang/gcc 接受。
- **根因**：raw 串把反斜杠原样交给词法分析器，MSVC 与另两家在「`\u` 后是否算通用字符名」
  上判定不同；测试要的是**喂给解析器的字节序列**，不是 C++ 字面量写法。
- **修法**：这类夹具一律写转义普通串（`"{\"a\":\"\\uD83D\\uDE00\"}"`），字节不变、三家同形。
- **落点**：`updater/tests/manifest_test.cpp:101-102`（注释写明原因）＋同文件另一处代理对用例。
- **怎么验**：同 D1 五点锚（旧红 `:101`／`:114`，新绿），且 mac 侧 `manifest_test` 复跑仍 ALL PASS
  ——改写法不得改变解析器输入，否则是改测试而不是修可移植性。

## D3 档位口径串面（Simple 的包体签名门混进契约测试）

- **症状**：`release_chain_v2` 在 Windows 红，红因是「包体未 Authenticode 签名」——而它验的
  本该是「带信封的 v2 链」。
- **根因**：契约探针刻意登记密钥、断言 `key_id`，即已选择 High 语义，却把 `security_level`
  留在默认 Simple，于是 Simple 的第 ③ 条（操作系统包体签名）被卷进契约面。
- **修法**：取包腿显式 `SecurityLevel::High`（走 `pkg_sign.h` 注明的 DigestOnly 既有口径），
  一处改完全平台同规。**否决**两条替代方案：把夹具改用非代码扩展名＝把发现藏起来；
  在探针里加 `#if defined(__linux__)` 分档断言＝让同一契约在 Windows 上不被验。
  分档断言只适合 `pkg_sign_test`（它验的就是档位本身）。
- **落点**：`updater/tests/release_chain_v2_probe.cpp:142`；档位语义注释在
  `updater/include/fns/updater/config.h:36-44`。
- **怎么验**：mac 侧 Simple 本就放行＝本机造不出红，**刀只在 Windows 落**；H255 实测该探针
  从红转绿，且全程无需规避旗标。连带产品侧后果已写进展品文案与 api：
  `4572a86`（`fns release` 在 Windows 未签时出声）＋`1ca1bbc`（中英 api 的 Simple 边界段）。

## D4 Windows 未签自家包 × 默认 Simple 档

- **症状**：`fns release` 只报黄列（`sign(binary) windows authenticode: skipped(no-credential)`），
  没说下游会拒装——用户以为「链跑通了」，实际自家更新器吃不下自家包。
- **根因**：分级降级（§5.3）让链继续，但 Simple 档要求包体签名，未签即不匹配。
- **修法**：在未签分支追加出声预警，写清两条出路（补凭据重跑该阶段，或下游显式 High＋登记公钥）；
  并把这条后果写进中英 `docs/api.md` 的 Simple 边界段。能力矩阵／README 不复述，避免多一处漂移面。
- **落点**：`tools/cli/src/release_stages.cpp` 的预警串（含 `security_level=High` 那句）。
- **怎么验**：H255 真机首样本已取——`cli_release`／`cli_release_exec`／`cli_package`
  `100% tests passed out of 3`（Release，无旗标），且 `build/release_exec_probe/.cap-out`
  里黄列行之后紧跟预警两行原文（文件通道＝字节原样）。

## D5 未使用的平台辅助函数（GCC `-Werror`）

- **症状**：Debian13 GCC 14.2 报 `'extension_of' defined but not used` ＠`pkg_sign.cpp:31`，
  RC=1；mac 侧同样会撞 `-Werror`。
- **根因**：函数只被 Windows/macOS 分支调用，Linux 分支不引用它，而它写在平台守卫之外。
- **修法**：把定义收进 `#if defined(_WIN32) || defined(__APPLE__)`。**不加** `-Wno-unused-function`
  （豁免位＝把「这个函数在某平台确实没用」这条信息丢掉）。
- **落点**：`updater/src/pkg_sign.cpp:33-34`。
- **怎么验**：`g++ -std=c++23 -c -Wall -Wextra -Werror` 改前 RC=1、改后 RC=0。
  **新判例**：`-fsyntax-only` **不触发** `-Wunused-function`——用它验这类门会两版都回 0，
  得出假绿。必须真 `-c`。

## D6 `.cmake` harness 的捕获通道（ANSI 码页转码）

- **症状**：D3 修生效后，H255 上 `release_chain_v2` 没转绿，红挪到
  `[from-yml] 未落盘核对判据行`。非产品红、非探针红。
- **根因**：Windows 上 `execute_process(OUTPUT_VARIABLE)` 把子进程字节按**系统 ANSI 码页**
  （GetACP＝936）解码后再当 UTF-8 用；同一串 UTF-8 字节走文件通道＝原字节，走管道通道＝双编码。
  于是 harness 里任何中文 `MATCHES`／`STREQUAL` 在非 UTF-8 码页的 Windows 上永不成立。
  `file(WRITE)` 与脚本文件读取不受影响（字面串仍是干净 UTF-8）——坏的是捕获通道，不是字面串。
- **修法**：照同仓先例（`scripts/test_cli_release.cmake:29-34` 的注释判例＋同函数里的
  `OUTPUT_FILE`＋`file(READ)` 写法）把捕获改成文件中转；`test_release_chain_v2.cmake` 的 9 处
  捕获点全部换成 `cap_run` 函数。只动 harness，不动产品输出。
  该先例还写明为什么 CI 看不见这类红：**windows-2022 runner 的 ACP＝437，中文判据在那儿
  「侥幸通过」＝码页相关，不可依赖**。
- **落点**：`scripts/test_release_chain_v2.cmake:40`（`cap_run`）与 :59/:88/:126/:132/:158/:163/:179/:193/:200。
- **怎么验（判据闭环）**：字节真值对照（文件通道 vs 管道通道）＋修复前红在该断言＋修复后 H255
  `Passed`＋mac 同绿＋**变异**（把判据换成盘上不会出现的中文串，红因仍落在同一条 FATAL＝判据非空转）
  ＋还原＝绿。
- **残余面与门**：`scripts/test_cli_release_exec.cmake:613/:622` 仍用 `OUTPUT_VARIABLE`，但只捕获
  `cmake -E md5sum` 的十六进制＋路径（纯 ASCII，且按 hex 等值比较）＝不在缺陷类内。为防同类回归，
  已加结构门 `scripts/check_cmake_capture_channel.py`（＋契约测试
  `scripts/test_check_cmake_capture_channel.py`，已接进 `ci.yml` quality 作业）：
  「管道捕获值参与含非 ASCII 字面串的比较」＝红，文件通道与纯 ASCII 比较＝放行。

## D7 CPack 包内版本（`#33`）

- **症状**：`fns release`／CI 重命名后的资产名是对的（`Fenestra-<tag>-windows-x64.zip`／
  `-linux-x64.tar.gz`），但**包内顶层目录名**恒 `Fenestra-0.1.0-*`——v0.2.1 亦同状。
- **根因**：`CMakeLists.txt` 的 `set(CPACK_PACKAGE_VERSION "0.1.0")` 硬写，而工程
  `project(fenestra LANGUAGES CXX)` 不带 VERSION，发布链的 tag 版本从未进入 CPack。
- **修法**：新增可注入的缓存变量，缺省保持旧值⇒未注入时本地产物逐字节不变（向后兼容）：
  `CMakeLists.txt:2003-2004`（`FENESTRA_RELEASE_VERSION`）；release.yml 的 windows Configure
  （:140）与 linux Configure（:336）注入 `-DFENESTRA_RELEASE_VERSION=${{ needs.meta.outputs.version }}`。
  **不改 `ci.yml`**：CI 没有 tag 派生版本，在那里造一个＝引入第二真源。
  **不动 mac 发布腿**：mac 资产由 `cmake --install`＋`ditto` 直接命名，不走 CPack。
  **不用**「project VERSION」方案（把版本真源搬进 CMakeLists）与「tar 事后改名」方案
  （破 `SOURCE_DATE_EPOCH` 逐字节钉扎）。
- **怎么验**：`cpack -G TGZ` 缺省＝`Fenestra-0.1.0-Darwin.tar.gz`／顶目录同名（反向锚：未注入不变）；
  注入 `9.9.9`＝`Fenestra-9.9.9-Darwin.tar.gz`／顶目录 `Fenestra-9.9.9-Darwin/`；`cpack -G ZIP`
  同面（对应 windows 便携 zip 生成器）；变异锚＝在**修复前**的树上传 `-DFENESTRA_RELEASE_VERSION=9.9.9`，
  CPackConfig 仍写 `0.1.0`（证明旗标是真机制而非顺带绿）。
- **DEB 面（已于 Debian 13 真机补测，2026-12-07，树钉 `01bb273`、隔离目录 `~/fns33-deb-20261207`）**：
  `-DFENESTRA_ENABLE_DEB=ON` 时 CPack 生成器列表＝
  `TGZ;DEB`，缺省配置 `CPACK_PACKAGE_VERSION "0.1.0"` ⇒ 产物 `fenestra_0.1.0_amd64.deb`、
  `dpkg-deb -f` 的 `Version: 0.1.0`（反向锚＝未注入时旧行为逐字不变）；同一 build 目录改注入
  `-DFENESTRA_RELEASE_VERSION=9.9.9` 后 `cpack -G DEB` ⇒ `fenestra_9.9.9_amd64.deb`＋`Version: 9.9.9`，
  包内 `./usr/bin/fns`／`./usr/bin/fns_plugin_host` 齐备（证 DEB 链本身可用，不是空壳产物）。
  该面与 TGZ／ZIP 共用同一个 `CPACK_PACKAGE_VERSION`，机制同一条，故无需在发布链上另加旗标。
  注：`CPACK_DEBIAN_PACKAGE_SHLIBDEPS=ON` 需要 `dpkg-dev`（`dpkg-shlibdeps`），缺失时 `cpack -G DEB` 会红——
  这是打包机依赖，不是本缺陷的一部分。

## D8 Windows 作业的默认壳是 pwsh：行尾反斜杠不续行＝旗标静默丢失

- **症状**：Release run `47824342939` 的 windows／step 4「Configure」红，报
  `The term '-DFENESTRA_ENABLE_UPDATER=ON' is not recognized as a name of a cmdlet…`；
  而同一段日志里 cmake 已经 `Configuring done`＋`Build files have been written`——
  **配置成功的那次没吃到 updater 三旗标**。
- **根因**：GitHub 的 windows runner 在步骤未写 `shell:` 时默认用 **pwsh**，而 pwsh 的续行符是
  反引号，不是反斜杠。于是 `cmake … \` 与下一行 `-DFENESTRA_…=ON` 被当成两条语句：
  第一条多收一个字面 `\`，第二条被当命令名。Linux/macOS 作业默认 bash，同写法合法。
- **影响面（现测归属）**：两行式写法由 `07c07cf`（WP-6）引入，且 `07c07cf` **不是**
  上一个 CI 绿顶 `f683412` 的祖先（`f683412` 处仍是单行写法）⇒ 历史绿账不被本条覆写；
  但自此之后 windows 的 `build-rel`／`build-pack` 会把 `FENESTRA_ENABLE_UPDATER`／
  `_BACK`／`_SIGN` 全丢掉——**红只是表象，真正的危害是「配置面被悄悄换掉却仍可能绿」**。
- **修法**：这类步骤显式写 `shell: bash`（或把命令收成单行）。落点＝
  `ci.yml` windows 作业「Package build (updater, signing tools)」与
  `release.yml` windows 作业「Configure」；两处注释都写明为什么不能省 `shell:`。
- **怎么验**：本地同形对照（pwsh 7.7 vs bash 跑同一段两行块）＝bash 一次调用收到全部旗标、
  pwsh 打印 `A \` 后把旗标行当命令名报错；再配结构门
  `scripts/check_workflow_shell_channel.py`（六例自测：坏形态点名到 job／step／行号，
  显式 bash、单行写法、Linux 作业均不误伤，显式 pwsh 仍拦）＋全仓 7 个 workflow 扫描 0 命中。
- **判据**：报「windows 面已验」除了文件名／测试号锚（§0），还要证**旗标真进了 cmake**——
  看该步日志里 configure 前的命令行或该档注册的测试总数，别只看 job success。

---

## D9 测试里的编译期锚用 `CHECK`：MSVC 是 C4127，`/WX` 直接抬成编译错

- **症状**：CI run `47826472586` 的 windows／step 9「Package build (updater, signing tools)」与
  Release run `47826472565` 的 windows／Build **同因**红，整本日志只有这一条：
  `updater\tests\cancel_event_test.cpp(127,5): warning C4127: conditional expression is constant`
  ＋同位置 `error C2220: the following warning is treated as an error`。
- **根因**：每个 v2 测试自带 `#define CHECK(cond)` 展开成 `if (!(cond))`。当被断言的是
  **编译期事实**（此处＝electron 别名 `kOnNextLaunch` 就是默认档 `InstallPolicy::DeferredAtStartup`），
  条件恒真／恒假。clang／gcc 默认不对 `if` 的常量条件报警，MSVC 报 C4127；
  `fns_apply_warnings` 统一带 `/WX` ⇒ 警告即错误。**mac／Linux 全绿完全不覆盖这一条**（同 §0 的口径）。
- **修法**：编译期可判定的锚一律 `static_assert`（违规在编译期就拦，比运行期 CHECK 更强）；
  只有需要真跑一遍才知道的事实才留 `CHECK`。落点＝`updater/tests/cancel_event_test.cpp:127-129`
  （修笔 `0934bcd`）。**不加豁免位**（`#pragma warning(disable:4127)`／`/wd4127` 违本仓「结构修法优先」规）。
- **面覆盖怎么证**（这条最容易漏成「撞到一个算一个」）：把该步日志的 TU 回显清单拉出来比对——
  本次 `build-pack` 编译了 275 个源文件，`updater/tests/*.cpp` **26/26 全在其中**，
  而整本 error 只有 1 条 ⇒ 同类站点在 v2 测试面已穷尽。取清单时要先 `tr -d '\r'`
  （Windows 日志是 CRLF，行尾锚 `$` 不加处理会 0 命中而误判成「没编到」）。
- **后置锚**：修后顶端 `0934bcd` 的 Release windows＝`completed/success`（该腿与 build-pack 同旗标同树）。

---

## 复用清单（下次在中文 Windows 上跑 v2 之前）

1. 无旗标 `cmake -S . -B build-rel -G "Visual Studio 17 2022" -A x64`＋全量 build＋`ctest -C Release`：
   **任何需要额外 `/D` 或 `-Wno-` 的写法都算缺陷**，按 D1／D2／D5 的结构性修法处理，不加豁免位。
2. harness 若新增中文判据，先跑 `python3 scripts/check_cmake_capture_channel.py`（同规则也适用于
   新写的 `.cmake` 测试）。
3. 取证落盘按仓内 cmd/pwsh 批处理纪律：批必须自落盘、CRLF、纯 ASCII 优先；判绿以产物为准，
   不以 ssh 返回码为准（详见 `docs/catchup-release-chain.md` 与真机取证档）。
4. 报「Windows 面绿」必须带日志名与测试号（如 `#57 Passed 32.72s`），并说明码页环境。
5. 改 workflow 的 windows 步骤时先跑 `python3 scripts/check_workflow_shell_channel.py`：
   未写 `shell:` 的 windows 步骤默认 pwsh，反斜杠续行会让构建旗标静默丢失（D8）。
6. 新写测试锚点时先问「这条件编译期能不能判定」：能就用 `static_assert`，用 `CHECK` 会在
   Windows 侧变成 C4127＋/WX 的编译错，而 mac／Linux 永远看不见（D9）。
