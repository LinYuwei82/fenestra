# 交付产物面（同前端 423B index.html，两侧各自真产包）

口径纪律：exe／安装器／压缩镜像三档**分列不混算**；每件＝字节＋sha256＋构成注。
同机性：mac 件全部本机 arm64；Windows 件全部 PC@192.168.2.200。
同源前端＝同一份 423B `index.html`（Tauri 风格 `import("./__tauri__/tauri.js")`）分别喂两侧。

## mac（fenestra `fns` CLI 真产 ＋ CPack 对照 ＋ Tauri bundle）

| 形态 | 产物 | 字节 | sha256 | 构成注 |
|---|---|---:|---|---|
| 应用裸 exe（默认档） | `/tmp/fns29-app/minimal/build/minimal` | 1,097,288 | `792be9dcdd13d025a80a7b32fcc8ba1e9736781959c74c5ca9789283e6e2b361` | 前端已 embed（assets 进可执行） |
| 应用裸 exe（-Oz 档） | `/tmp/fns29-app/minimal-oz/minimal` | 1,040,280 | `2c67bfa091835a9410b165f07a21dca6b07441a84341209ca71d9ff457bd4e6e` | 同上，size profile 构建 |
| fns package ZIP（默认） | `dist/minimal-0.1.0-macos-arm64.zip` | 361,457 | `e0c5234722770db98882e1b20b667856a822491619f890bb56c2955f93c2509a` | **单条目 `minimal`（裸 exe，非 .app）** |
| fns package ZIP（-Oz） | `dist-oz/minimal-0.1.0-macos-arm64.zip` | 222,911 | `b8206dc50fc095776ce86dd1fe14245784d50a12931a631fca879169b8c86cc2` | 同上 |
| fns package DMG（默认） | `dist/minimal-0.1.0.dmg` | 718,009 | `7a80c6adc9dadb42c2718acb42392000c5dd8787ec65fecb6765130758a7a5da` | hdiutil 收编 .app（内仅 `MacOS/minimal`＋`Info.plist`，未签名） |
| fns package DMG（-Oz） | `dist-oz/minimal-0.1.0.dmg` | 257,803 | `0e07ec34b686fb5b9754142fd2e8509a537895634808437eabee4c19000bb0c5` | 同上 |
| CPack framework DMG | `cpack-framework/Fenestra-0.1.0-Darwin.dmg` | 524,051 | `8b3ac484d86ebaf3381fb75cd051059b4dc1380fbe247ac0d176308454f28804` | 框架开发包（非应用），另列 |
| CPack framework TGZ | `cpack-framework/Fenestra-0.1.0-Darwin.tar.gz` | 510,101 | `a26146f0aea13391cf5bbd4ec70e9638dddbc3cd41f8a2ce46371b240de82225` | 同上 |
| Tauri .app exe | `target-z/.../minimal.app/Contents/MacOS/minimal` | 3,426,112 | `26b471e1b0b788a9102fb582f0402407b01e9e35282ea7702a77ca609927bbe3` | z 档；bundle 另含 `icon.icns` 16 KiB＋`Info.plist` 4 KiB（前端已 embed 进 exe）；bundle 合计 3,439,746 |
| Tauri DMG（手动 hdiutil UDZO） | `target-z/manual.dmg` | 1,712,574 | `f4cf3ec3518d3a1f06e4b8bef8c559e375d6d0a08a5b6bc3c1880d4ad31044bf` | **口径注**：`bundle_dmg.sh` 在本机 Finder AppleEvent -1712 失败，改手动 `hdiutil create -format UDZO` 打同一 .app；与 fns DMG 同为压缩镜像档可比 |
| Tauri DMG（UDBZ） | `target-z/manual-udbz.dmg` | 1,587,646 | `412dccee84a7c3430bab973078816d73c15fa41bfe3468aa3abd5076036afcab` | 同上，bzip2 压缩变体 |

DMG 行直读：fenestra -Oz DMG 257,803 vs Tauri UDZO 1,712,574＝**6.6×**（同机、同为未签名单 .app 卷、同压缩工具 hdiutil；压缩算法差异由 UDBZ 1,587,646 行兜住，结论稳）。

## Windows（PC@192.168.2.200）

| 形态 | 产物 | 字节 | sha256 | 构成注 |
|---|---|---:|---|---|
| 应用 portable exe（默认 profile） | `D:\fns29-app-win\build\Release\minimal.exe` | 956,928 | `b840e88710fca888349a8419900cf1f83f83853ad2fb2a7136486fe55207c6d7` | `fns build` 真产（同机 mac 缺 zstd 判定后走 `fns embed --compress=none`） |
| 应用 ZIP（`fns package --targets zip`） | `D:\fns29-out-win\minimal-0.1.0-windows-amd64.zip` | 410,627 | `139c85c8fa1f90a7130ece5e4c4b72b40588648ab9757ee3181b6fc3f444e8bf` | `cmake -E tar` 直出；**条目仅 `minimal.exe`**——`WebView2Loader.dll` 不在包内（运行需 Loader 同目录或系统 PATH；验收运行是手工并置 Loader 后跑通的，如实记） |
| NSIS 安装器（`fns package --targets nsis`→CPack `-G NSIS`） | `Fenestra-0.1.0-win64.exe` | 740,894 | `f47351346c8d3ecb819d6a223a0572b79da3d62c1da620466b7dfa7c39d2a9ba` | 本机 CPack 找到 `C:\Program Files (x86)\NSIS`（`where makensis` 反而 RC=1 不在 PATH）；一次真产成功 |
| MSI | — | — | — | **该平台不产出此形态（本机无 WiX）**，显式登记 |
| Tauri z 档 exe 同工具 ZIP 对照 | `D:\fns29-tauri-z.zip` | 1,157,481 | `8f72c4a103033c109070539d9fb1dd9d8193914319ea210ec88b7eed1d0ab8c2` | 内件＝裸 `minimal.exe` 2,765,824（`fd0c3d2f…188a`）；用与 fenestra 同款 `cmake -E tar --format=zip` 打，剥掉两侧打包器差异后的纯压缩对照 |
| 框架 CPack ZIP（开发包，另列） | build-rel 634,273 / build-size 529,853 | | rel `a86b2dda59e42b9a175734a65042f5cf997a2e055b37f9a342e5fe51623fccbe`／size `6770ee71f3a71280870a43d7bb68fbacddc7699b883624b08e29d19b6a54b9cd` | 条目＝`bin/{fns.exe,fns_plugin_host.exe,WebView2Loader.dll}`＋include＋lib；框架分发面，不与应用档混算 |

## 跨平台形态对照总表（本轮实产，行＝形态，判据「每平台一档不缺地产物」）

| 形态 | mac | Windows | Linux |
|---|---|---|---|
| 裸可执行 | ✅ 1,040,280（-Oz） | ✅ 956,928 | ⬜ 未跑（Debian L2 时段未确认） |
| ZIP | ✅ 222,911 | ✅ 410,627 | ⬜ 同上 |
| DMG | ✅ 257,803 | 该平台不产出此形态（显式） | — |
| 安装器 | —（mac 安装面＝DMG） | ✅ NSIS 740,894；MSI＝本机不产出（无 WiX） | AppImage/DEB＝未跑（同一 L2 约束） |
| TGZ（框架 CPack） | ✅ 510,101 | ✅（zip 形态 529,853） | ⬜ |

依赖闭包与系统运行时诚实账（VC 运行库／WebView2Loader／系统 WebView2 Runtime）见 `windows-size-ladder.md` 末节。
