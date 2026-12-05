# fenestra vs Tauri 2 尺寸实测档（2026-12-06 凌晨）

跨平台桌面框架体积口径的**同机对照**实测。此前对外/社区数字混着平台、profile 和产物形态引，
本档把三者钉死，供 docs 与对外材料引用。原始读数见 `logs/size-results-20261206.txt`。

## 结论表（macOS 15.8.3 / arm64，裸可执行）

| 档 | Tauri 2.13.0 | fenestra | 倍数 |
| --- | --- | --- | --- |
| 默认 release，未 strip | 10,253,824 B | 1,094,440 B | 9.4× |
| 默认 release ＋ `strip -x` | 7,038,544 B（6.71 MiB） | 777,656 B（759 KiB） | 9.1× |
| 体积优先（`opt-level="s"` ／ `-O3`+dead_strip） | 3,220,800 B | 705,008 B（688 KiB） | 4.6× |
| **双方各自最省（`opt-level="z"` ／ `-Oz`+dead_strip）** | **2,418,864 B（2.31 MiB）** | **563,968 B（551 KiB）** | **4.3×** |
| `__text` 段（最省档） | 1,605,168 B | 288,056 B | 5.6× |

两条可直接引用的判读：

1. **「可小于 600KB」在 mac arm64 实测成立**＝551 KiB，前提是完全走显式体积档
   （`-Oz -DNDEBUG` 覆盖工程默认 `-O3` ＋ `-Wl,-dead_strip` ＋ `strip -x`）。
   工程默认 Release 口径是 759 KiB。docs 现有目标值是
   [cpp-desktop-framework.html](../../cpp-desktop-framework.html) 的 `< 3 MB`，本档远优于该目标。
2. **Tauri 官方首页宣称的「最小 600KB」在本机不可复现**：依赖树裁到只剩 `tauri` 一个 crate
   （零插件、无 tray/dialog/spawn）、前端 423 B、图标 299 B，再叠 `opt-level="z"` +
   `lto="fat"` + `codegen-units=1` + `panic="abort"` + `strip=true`，仍是 **2.31 MiB**。
   社区流传的 2.8–3.9 MB 是 **Windows x64 exe** 口径，与 mac 不可互推。

差距来源是代码段而非资源：Tauri 1.53 MiB `__text`（Rust std + tokio + serde_json +
wry/tao/muda/keyboard-types 的单态化）vs fenestra 281 KiB。两侧前端体量相同时该比值不变。

## 环境与源码锚

| 项 | 值 |
| --- | --- |
| fenestra 源 | `HEAD = d11ab6c79b4a01dac50eb092e636d093651aa6ba`；**测量当时** dirty 5 项全在 `docs/evidence/`，`src/`＋`include/` 净 ⇒ 所编框架源即 HEAD（默认 Release 实编 flags＝`-O3 -DNDEBUG`，见 `logs/profile-proof.txt`） |
| 对照 crate | tauri 2.13.0 ＋ tauri-build 2.8.0 ＋ serde/serde_json，依赖树 **212 个 crate**（三档日志各自 `Compiling` 唯一计数一致） |
| 工具链 | Apple clang 17.0.0（clang-1700.6.4.2）、cmake 4.4.2、rustc/cargo 1.100.1 |
| fenestra 样本 | `asset_smoke` / `ipc_smoke`：只链 `fns_kernel + fns_platform`，无业务代码、无内嵌资产 ⇒ 框架地板值 |
| zstd | 动态链接（`libzstd.dylib`），**不计入**二进制，非可裁项 |

## 对照工程三坑（原件 `tauri/`，`repro.sh` 已含）

1. 扁平布局（`tauri.conf.json` 与 `src/` 同级，非模板的 `src-tauri/`）时 `frontendDist` 必须写
   `"dist"`；写模板惯常的 `"../dist"` 会让 `generate_context!` 报 *path doesn't exist*。
2. capabilities 查找路径是 conf 同级的 `../capabilities`，放错只影响权限嵌入，不影响尺寸。
3. 缺 `icons/icon.png` 时 `generate_context!` 直接 proc macro panic（报 *failed to open icon*）。
   本档用 299 B 纯色 128×128 PNG——**这一条对 Tauri 有利**（模板真实图标集更大），比值只会被低估。

`tauri/Cargo.toml` 存的是最省档（`opt-level="z"`）终态；`"s"` 档改一个字即可，见 `repro.sh`。

## `-Oz` 生效的后置证明（判据件）

- 只给 `-DCMAKE_CXX_FLAGS="-Oz"` 时 `flags.make` 是 **`-Oz -O3 -DNDEBUG`**——工程 Release 的 `-O3`
  在后面顶掉它，等于没生效。真生效需 `-DCMAKE_CXX_FLAGS_RELEASE="-Oz -DNDEBUG"`，
  `flags.make` 显示 **`-Oz -Oz -DNDEBUG`**（见 `logs/profile-proof.txt`）。
- **未 strip 的数不可跨 profile 横比**：`-Oz` 档未 strip 反而更大（1,034,568 > 993,336），
  符号表口径不同；本表一律以 strip 后与 `__text` 为准。

## dead_strip 风险与实测残项

`-Wl,-dead_strip` 对静态自注册是真风险。本档在 `-Oz` 树内实跑：

```
generated_registry_test: ALL PASS
command_runtime_test:    ALL PASS
```

**边界**：这两个是 library 级用例，未覆盖 WebView 侧的 e2e 注册面。把该档做成发布预设之前，
需补一次 e2e 反向锚（否则省下的 71 KiB 可能换静默功能缺失）；`-Oz` 的 IPC 吞吐代价也未测。

## 未测面（勿据本表宣称）

- **Windows / Debian 两平台未量**——本表只对 mac arm64 成立。
- **交付产物面未量**：`.app`/DMG/MSI/AppImage 一侧都没做，与"裸 exe"不同口径。
- 含前端资产的真实 fenestra 应用（如 `showcase_editor`）未量。
- `-Oz` 未进任何 CMake 预设，未做性能回归。

## 外部参照：真实 Tauri 2 发布产物（GitHub Release 资产，2026-10/11）

| 应用 | macOS arm64 | Windows | Linux |
| --- | --- | --- | --- |
| Pake V3.21.0（近空前端） | 12,637,572 B `.dmg` | 3,870,720 B `.msi` | 83,679,736 B AppImage |
| BongoCat v2.4.1（Vue3＋canvas） | 11,432,656 B `.dmg` | 11,018,656 B `.exe` | — |
| pot-desktop 3.0.7（带额外资源） | 36,444,036 B `.dmg` | — | 116,344,000 B AppImage |

同一框架跨打包格式差一个数量级 ⇒ 任何体积引用必须写明"哪个产物、哪平台、什么 profile"。

## 对外引用建议（只引这两条）

1. 「同机 macOS/arm64、双方各自体积优先编译档、strip 后裸可执行：**fenestra 551 KiB vs
   Tauri 2 2.31 MiB**（≈4.3×）」
2. 不写「600KB 跨平台成立」——目前只有 mac 实测，Windows/Debian 两档补齐前只说单平台。

## 目录清单

| 文件 | 内容 |
| --- | --- |
| `logs/size-results-20261206.txt` | 10 个产物的字节数＋sha256 全值＋`__text`（原始读数） |
| `logs/profile-proof.txt` | `flags.make` 的 `-Oz` 生效证明＋三档 profile 取值 |
| `logs/tauri-{build,opt,z}.log` | Tauri 三档 cargo 构建日志（各 212 crate 依赖清单） |
| `logs/fns-*.log` | fenestra 侧 cmake configure/编译日志 |
| `tauri/**` | 最小对照工程原件（含 `.cargo/config.toml` 的 rsproxy 镜像配置） |
| `regtests/*.out` | `-Oz` 树内注册面用例 stdout |
| `repro.sh` | 整条 ladder 的一键复现 |

提交注：`.gitignore:47` 的 `*.log` 会挡掉 `logs/*.log` 七件，入库需 `git add -f`；
`size-results-20261206.txt` / `profile-proof.txt` / `regtests/*.out` 不在忽略面内。

## 环境注（复现障碍）

- cargo 直连 crates.io 会卡在 `Updating crates.io index`（同端点 curl 0.36 s 即通），本档改用
  工程内 `.cargo/config.toml` 的 rsproxy sparse 镜像；系统无代理设置。
- `raw.githubusercontent.com` 下载超时，取仓库内容走 `gh api`。
