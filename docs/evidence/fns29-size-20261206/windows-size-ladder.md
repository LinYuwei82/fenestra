# Windows 平台 ladder（同机 PC@192.168.2.200，MSVC 14.44.35207，x64）

口径：同机同平台同 profile，裸可执行（exe 档）；每档三件套＝字节＋PE 段读数（dumpbin /headers `.text` raw）＋sha256。
安装器/压缩档在 `delivery.md` 分列，不与本表混算。

## fenestra ladder（样本＝examples/asset_smoke，ipc_smoke 交叉核对）

| 档 | 配置含义 | 字节 | `.text` raw | sha256 |
|---|---|---:|---|---|
| build-rel | CMake Release（`/O2 /Ob2`，`/INCREMENTAL:NO`） | 953,344 | `90000` | `bd1da1ce31faae5ff05dba456e4dd81166cee28264f19a8530db68eecc58ee85` |
| build-nostrip | rel ＋ `/OPT:REF /OPT:ICF /DEBUG:NONE`（Windows「strip 等价档」） | 953,344 | — | **`bd1da1ce…ee85`（与 build-rel 逐字节同）** |
| build-size | 尺寸优先档（`/O1 /Ob1` ＋ `/OPT:REF /OPT:ICF /Brepro`） | 806,400 | `70000` | `265c5c8cdfb2ea4df65fd0f85f6a6545c207777e142d9afbea89b50ce789c541` |

ipc_smoke 同树交叉核对（防样本偶然性）：
size 档 806,400 `d64ce179364d89249ced102182d39048d76cc3a0821f5b509c9c456ca7a81987`（restore 后重编复测同值，见 `reverse-anchor.md` 后置条件）；
rel 档 949,760 `a5acda9ed08cea697cbe8d0427f9192f611c1dc7302dc5c1413f8ce3aaa1683b`。

### 发现一：Windows「strip 等价档」在本工程是 no-op

build-rel 与 build-nostrip 产物**逐字节相同**（sha `bd1da1ce…ee85` 两度独立复算一致：p2 轮与 aux2 轮）。
MSVC 默认 Release 已带 `/OPT:REF`（链接器死代码折叠），本工程无 PDB 剥离增益面 ⇒ Windows 面报「strip 档」应如实写 no-op，而非 mac 式 `-dead_strip+strip` 增益。

### 发现二：编译档实证（vcxproj 不可作证据，须看 MSBuild 真命令行）

CMake 生成的 vcxproj **不含** `OptimizationLevel`/`MinSpace` 标签（flags 原样透传），曾致误读。
权威实证＝`MSBuild /v:detailed` 日志（`D:\fns29-rb-size.log` / `D:\fns29-rb-rel.log`）逐字行：

```text
CL.exe /c /I"D:\fns29-tree\include" /nologo /W4 /WX /diagnostics:column /O1 /Ob1 /D _MBCS /D WIN32 /D _WINDOWS /D NDEBUG ... /std:c++latest /permissive- ... /utf-8 /Brepro "D:\fns29-tree\examples\asset_smoke\main.cpp"     ← build-size

CL.exe /c /I"D:\fns29-tree\include" /nologo /W4 /WX /diagnostics:column /O2 /Ob2 ... /std:c++latest /permissive- ... /utf-8 /Brepro "D:\fns29-tree\examples\asset_smoke\main.cpp"                                            ← build-rel

link.exe /OUT:"...\build-nostrip\Release\asset_smoke.exe" /INCREMENTAL:NO ... /SUBSYSTEM:CONSOLE /OPT:REF /OPT:ICF ... /MACHINE:X64 /machine:x64 /Brepro asset_smoke.dir\Release\main.obj                                   ← 链接死代码消除实证
```

## Tauri 2.13.0 对照（同机 cargo 手写最小工程，`D:\fns29-tauri-win\{z,s,def}`，裸 cargo release 三档）

| 档 | profile 含义 | 字节 | `.text` raw | sha256 |
|---|---|---:|---|---|
| z | `opt-level="z"`＋`lto`＋`strip` | 2,765,824 | `1FDC00` | `fd0c3d2f5d1eafadc0bf9fe73c40e15ce3e1eed3111c9b1efbbfa73160ed188a` |
| s | `opt-level="s"` | 3,206,656 | `26C000` | `1f228722036273664caa56739226d52822818444b319f84027669ad04e17fdfd` |
| def | 默认 release | 9,110,016 | `632C00` | `c7451a590f9325d4d6fdce795a84cf651fa594dbd5f01e020adde2e3142d8258` |

实测中 certutil 旁路曾报「另一个程序正在使用此文件」（拷贝竞态噪声）；上表 sha 均为测量后对现存文件独立复算值（z 档 sha 与后续 zip 内件一致）。

## 比值（同机同平台 exe 档）

| 对照 | fenestra | Tauri | 倍数 |
|---|---:|---:|---:|
| 默认对默认 | 953,344 | 9,110,016 | **9.56×** |
| 尺寸档对最省档 | 806,400 | 2,765,824 | **3.43×** |

## 依赖闭包诚实账（dumpbin /dependents，`delivery.md` 复述）

- **Tauri z 档 exe**：导入表＝`ntdll/kernel32/user32/gdi32/advapi32/ole32/oleaut32/combase/shell32/shlwapi/comctl32/dwmapi/msimg32/imm32/bcryptprimitives` ＋ `api-ms-win-crt-*`（**CRT 静态内嵌**，无 VCRUNTIME DLL 导入）；WebView2 经 COM（combase）用**系统 WebView2 运行时**，无独立 Loader DLL 导入项。
- **fenestra minimal.exe（应用面）**：导入表含 **`WebView2Loader.dll`（需随包分发）**、`WINHTTP`、`dbghelp` ＋ **`MSVCP140/MSVCP140_ATOMIC_WAIT/VCRUNTIME140/VCRUNTIME140_1`（VC 运行库 DLL 族）** ＋ `api-ms-win-crt-*`。
- 系统运行时：两侧同依赖 Windows 系统 WebView2 Runtime；fenestra 额外依赖 VC++ Redist（Tauri 静态 CRT 无此项）。

## 与 mac 前置档的衔接

mac 裸可执行四档（`-Oz`+dead_strip+strip **551 KiB** vs Tauri 最省 **2.31 MiB**＝4.3×）见 `docs/evidence/fns-size-20261206/`（`4c088bd`）。
Windows 面倍数（3.43×/9.56×）口径＝同机裸 exe，与 mac 数不可横混；两平台均无「strip 增益」可比性（Win no-op）。
