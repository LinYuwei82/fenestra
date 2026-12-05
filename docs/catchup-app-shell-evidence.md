# app:// 真实站点端到端证据归属与复跑基线（fenestra#15 决策记录）

> 状态：**已采纳（2026-12-05 夜，用户逐条裁定）**——决策点 1＝**b**（探针留 site 仓 `fenestra-desktop` 分支，定义复跑节奏）；决策点 3＝**暂关**（mote 装载路线不动，只记前提与重开条件，不立设计文档）；决策点 2（当前 fenestra HEAD 重跑刷新基线）**由并行会话主导**，本文只登记其产物指针与取证缺口，不代其定论。
> 锚点对本会话读到的 fenestra main `488eade`、site `fenestra-desktop` `d575be2`、mote main `a787bd3` 源码逐条复核；site `desktop/src/main.cpp` 此刻在途未提交（另有会话改写），故只引函数名不引行号。未核实项标「待核」。体例对齐 `catchup-window-system.md` / `catchup-release-chain.md`。

## 1. 目标与边界

**目标**：给「真实多页站点跑通 `app://` 内嵌资源栈」这份端到端证据定三件事——归属在哪、什么条件下必须重跑、mote 装载路线是否合流。

**边界（不做）**：不把探针代码搬进 fenestra（1a 未采纳，见 §3）；不改 site 仓任何文件（那边主导，本文只在 §6 列待回填文案）；不改 mote（决策点 3 暂关）；不新增 CI job；框架侧合成站覆盖（`asset_smoke` / `not_found_smoke` / `navigation_test`）不在本文范围——issue 正文已声明其「已有覆盖」，本会话按源码复核为真（§2 行 6）。

## 2. 现状盘点（证据，引用前先核）

| 事实 | 锚点 |
| ---- | ---- |
| 探针资产在 site 仓 `fenestra-desktop` 分支，4 文件 **+565 行**（`desktop/CMakeLists.txt`、`README.md`、`src/main.cpp`、`.gitignore`）；分支顶端 `d575be2`＝「回填 fenestra #14/#15 台账指针，声明 d2e442e 基线时效」，`origin/fenestra-desktop` 同 sha（已推） | `git -C /Users/lin/Projects/site diff --stat main...fenestra-desktop`、`git ls-remote --heads origin`（本会话实测 20:30） |
| **旧基线严重过期**：探针 README 声明验证基线＝fenestra `d2e442e`（2026-12-01 23:29，「404 回退按成功处理＋补 `NewWindowRequested` 拦截」）；`d2e442e..488eade`＝**263 笔**。issue 正文写「当前 main 已到 `e7c38f4`」也已过期——`e7c38f4..HEAD` 再 **+86 笔** | `git log -1 --format=%ad d2e442e`；`git rev-list --count d2e442e..HEAD`、`e7c38f4..HEAD` |
| 外壳真实改动只有两行配置（整站 21 文件 `fns embed` 内嵌、目录 URL／MIME／404／外链全归框架） | site `desktop/README.md`「外壳只做两件事」节 |
| 目录式 URL 双层兜底在源码可见：URL 末尾 `/` → `index.html`（映射层）＋精确路径未命中再试 `<path>/index.html`（内存提供者层） | `include/fns/kernel/asset.h:27`、`src/kernel/asset.cpp:136-137`、`:183`、`:197`（`asset_path_from_url` 定义）、`:222-226` |
| 三后端各自消费同一入口，`NewWindowRequested`／导航拦截按 `url_policy` 判定 | `src/platform/windows/webview2_asset.cpp:83`、`src/platform/macos/cocoa_delegates.h:29`、`src/platform/linux/x11_webview.cpp:199`；`include/fns/kernel/url_policy.h`、`src/kernel/url_policy.cpp`、`src/platform/windows/webview2_navigation.h`、`webview2_new_window.h` |
| 框架侧合成站 e2e 确有覆盖（issue 正文口径成立）：`asset_smoke`／`not_found_smoke` 两个真子进程 e2e ＋ `navigation_test` | `examples/asset_smoke/main.cpp`、`examples/not_found_smoke/main.cpp`、`tests/navigation_test.cpp`；注册项按名检索 `CMakeLists.txt` 的 `add_executable(asset_smoke …)`／`add_executable(not_found_smoke …)` 与 `fns_add_e2e_test(asset …)`／`fns_add_e2e_test(not_found …)`（钉 `488eade`＝1302／1322／1401／1420；**本仓工作树常见在途改 `CMakeLists.txt`，行号会漂，按名检索勿按行号**） |
| **mote 两个 fenestra 外壳零使用 `app://`／`asset_provider`**：生产态组装磁盘页并返回带 `#g<generation>` 的 `file://`，开发态走 `MOTE_DEV_URL`→Vite；全仓检索 `asset_provider\|app://\|make_embedded_assets` 仅命中一处 docs 描述（框架内置关于页 URL，非外壳装载） | mote `shell/fenestra_win/mote_fenestra_win_page.h:7`、`:11`；`mote_fenestra_win_window.inc:105`、`:116`；`shell/fenestra_mac/mote_fenestra_page.mm:175`；`mote_fenestra_page.inc:12`、`:23`；docs 命中 `docs/设计-Windows关于页接入框架AboutOptions.md:23` |
| 探针平台分档：`main.cpp` 内 `_WIN32` / `__APPLE__`（`make_cocoa_platform()`）/ else（`make_x11_platform()`）三分支已写；README 的构建配方是 Windows-only（VS 2022 generator、`.exe`、`D:\projects\fenestra`），**mac/Linux 面无历史档位** | site `desktop/src/main.cpp`（在途，函数名 `probe_message` / `--selftest` / `--click-probe`；构建期 `desktop/CMakeLists.txt` 由 `FENESTRA_ROOT` 决定框架源） |
| 本轮 macOS 重跑首轮产物**已落盘**（并行会话，只读引用，非本文定论）：`desktop/build/selftest-report.json`（mtime 20:31:45，6 行 JSONL＝4 相位＋urlPolicy＋summary），summary＝`phases=4 rejected=0 timedOut=false unexpectedFailure=false notFoundNavFailed=false`；urlPolicy 7 键与 README 的 Windows 档逐位一致（4 真 3 假） | `desktop/build/selftest-report.json`；对照 `desktop/README.md`「外链导航拦截」判定表 |

## 3. 决策点 1：探针归属＝b（留 site 分支，定复跑节奏）

**结论**：`desktop/` 探针保留在 site 仓 `fenestra-desktop` 分支作为证据资产，不搬进 fenestra、不合 site main；框架侧对这条栈的持续回归仍只由合成站（`asset_smoke`／`not_found_smoke`／`navigation_test`）承担，真实站点级证据按 §4 的节奏人工触发复跑。

**理由**：

1. **fixture 的真实性来自站点本身**。整站 21 文件、真实 `[data-manifest]` 9 行校准、真实 OSS CORS 依赖，都是站点仓的活体资产；搬进 fenestra `examples/` 就必然要缩成合成站，而合成站形态 `examples/asset_smoke` 已经存在——1a 的边际收益只剩「CI 自动」，代价是养第二份会漂移的站点副本。
2. **1a 会引入 fenestra 不该有的耦合**。探针依赖 `dl.xiaotu.online` 的 CORS 实况、真实外链 `example.com`、真实 Chrome 接管观测（README 记「点击前后进程窗口数＋系统浏览器新窗口」双重观测）。这类断言进 CI＝外部服务一抖动就红，与 CI 现有的自包含纪律不符。
3. **1c 属产品决策且证据链不因此变强**。是否把 `desktop/` 作为站点官方桌面发行形态，取决于要不要真发桌面版；在决策落地前把它合进 site main，等于把一次性探针当生产入口维护。

**未选项的代价（如实记账）**：`app://` 栈在产品侧仍**零持续回归**——mote 不用它（§2 行 7），fenestra 自测只用合成页。真实站点级结论的正确性从此取决于 §4 是否真被执行。这是 b 的已知代价，非疏漏。

## 4. 复跑节奏（b 的可执行定义）

### 4.1 失效触发集（动到＝必须复跑并回帖）

| 契约面 | 路径（改动落在这些文件即触发） | 最小复跑集 |
| ---- | ---- | ---- |
| 资源映射与 MIME | `include/fns/kernel/asset.h`、`src/kernel/asset.cpp`、`src/platform/windows/webview2_asset.{h,cpp}`、`src/platform/macos/cocoa_webview.mm`、`src/platform/linux/x11_webview.cpp` | `--selftest`（四相位）＋ 目录 URL 断言 |
| URL 策略与新窗拦截 | `include/fns/kernel/url_policy.h`、`src/kernel/url_policy.cpp`、`src/platform/windows/webview2_{navigation,new_window}.h`、`src/platform/macos/cocoa_delegates.h` | `--selftest` ＋ `--click-probe`（真实鼠标，见 §4.3） |
| CSP 组装 | `include/fns/kernel/csp.h`、`src/kernel/csp.cpp`、`src/kernel/config*.cpp` | `--selftest` 的 csp／违规字段比对 |
| 内嵌资源生成（打包面） | `tools/cli/src/embed.{h,cpp}`、zstd 相关分支 | 全量（含 §4.4 的 zstd 档） |
| WebView 宿主生命周期／消息通道 | `include/fns/kernel/webview.h`、`runtime_config.h`、`src/kernel/runtime*.cpp` | `--selftest` ＋ 看门狗／回执序号守卫是否仍成立（与 fenestra#14 同触发集） |

### 4.2 不触发集（不要求复跑）

CLI 发布链／updater／签名／插件宿主／文档站的改动不触发本探针复跑；纯应用侧（site 站点 HTML/CSS）改动只影响「站点仍能被原样装载」这一层，按 4.1 首行的资源映射面处理即可。

### 4.3 平台面（分档记账，不得互代）

- **Windows**：README 既有档（基线 `d2e442e`）在 §4.1 触发后须重跑；`--click-probe` 的真实鼠标＋Chrome 接管双重观测**只在有真人/真桌面环境时执行**（远程会话与安全桌面限制见既有判例，不可用日志推断代替）。
- **macOS**：本轮 20:31 的 `--selftest` 首轮即此档（cocoa 分支从「预埋未验证」转「已验一次」）；click-probe 若未跑，须显式记「未验证」，不得由 Windows 档外推。
- **Linux（X11）**：`make_x11_platform()` 分支目前零档位，触发时须单独建档。

### 4.4 产物与回帖格式（落地说明）

一次合格复跑＝issue 回帖含四件，缺项写「未执行＋原因」，不得省略：

1. **钉住的 sha**：`FENESTRA_ROOT` 指向的工作树**当时 HEAD 全 40 位**＋工作树是否干净。探针当前直连主工作树（实测 `build/CMakeCache.txt`：`FENESTRA_ROOT:UNINITIALIZED=/Users/lin/Projects/fenestra`），若复跑期间主树继续前进，则报告所验证的代码状态不可追认——复跑前必须先记 sha，或改用隔离 worktree。
2. **selftest 退出码**＋`selftest-report.json` 的 summary 关键字段（`phases` / `rejected` / `timedOut` / `unexpectedFailure` / `notFoundNavFailed`）。
3. **click-report.json 关键字段**（`probeTarget` / `clicked` / `secondNavigation` / `stayedOnApp` / 最终 href）＋进程窗口数前后对比＋系统浏览器接管观测；未跑则标「未验证」。
4. **报告产物原件留档**（JSON 文件名＋路径；平台、构建 generator、zstd 档 `N zstd / M raw`）。

### 4.5 时效声明

site `desktop/README.md` 已有台账指针段（声明基线 `d2e442e`、#15 重跑落地前结论不随 main 前进自动成立）。每轮复跑后该段的基线 sha 须改写为当轮钉住的 HEAD——**README 与最新复跑档位不一致时，以最新复跑为准并回写 README**，否则「时效声明」本身成为第二处漂移。

## 5. 决策点 3：Mote 装载路线＝暂关（不立设计文档）

**结论**：本轮**不**用 `app://` 内嵌资源替换 mote 的 `WritePage` 磁盘组装。#15 的 3 号子项在此**显式关闭**，前提如下。

**成立前提（即关闭依据，均已源码复核）**：

- mote 的页面是**运行期生成物**，不是构建期静态资产——`WritePage` 每次把 editor.html/css/js 与当前会话状态组装后落盘并回带 `#g<generation>` 的 `file://` URL（mote `shell/fenestra_win/mote_fenestra_win_page.h:7`、`:11`，`shell/fenestra_mac/mote_fenestra_page.mm:175`）。`app://` 内嵌栈是「构建期定死的只读资源」模型，替换只能覆盖静态骨架，动态页仍需另一条装载路＝两条路并存，`#g` 机制反而更难删。
- mote 的更新清单走原生 HTTP，主动绕开 webview 跨域路径，因此不依赖探针所验证的那条栈。
- 「框架能力空转」已由 §3 的代价记账承接，不构成改动动机。

**重开条件（任一成立即在本 issue 或新 issue 重立设计条目，走「先定设计再实现」）**：

1. mote 需要随包分发只读前端资产（内置文档／帮助／离线站），即出现真实内嵌资源需求；
2. `%TEMP%` 磁盘页引发可复现缺陷（残留、权限、清理失败、并发覆盖）或 `#g` 缓存失效出现无法在现模型内修的案例；
3. 决策点 1 改判为 1c（`desktop/` 成为站点官方发行形态）——届时装载路线合流成为发行的一部分，须重新评估。

## 6. 判据映射与残项

| issue#15 判据 | 状态 |
| ---- | ---- |
| 决策点 1 有三选一书面结论（含理由） | ✅ 本文 §3（＋§4 节奏定义） |
| 决策点 1 指针回填：fenestra 侧文档记 issue 链接 | ✅ 本文；⏳ 建议再于 `docs/api.md` 目录式 URL 兜底段补一行指向本文（改共享文件，待批准） |
| 决策点 1 指针回填：site `desktop/README.md` 遗留问题节记结论 | ⏳ **残项**——site 仓由并行会话主导，本文不动它。待回填文案：「探针归属裁定＝留本分支（fenestra#15 决策点 1＝b）；复跑触发集与产物格式见 fenestra `docs/catchup-app-shell-evidence.md` §4；README 基线段随每轮复跑回写。」 |
| 决策点 2：当前 HEAD 重跑记录（退出码／click-report 字段／产物） | ⏳ **另一会话主导**。本会话实测到 macOS `--selftest` 首轮产物已落盘（§2 行 9），但**未构成基线定论**：sha 未钉、click-probe 未见档、报告未回帖。 |
| 决策点 3：结论「否」时 3 号子项显式关闭并注明前提 | ✅ 本文 §5 |

## 7. 风险与待核

- **复跑不可追认**：探针构建直连共享主工作树，主树同时有多个会话在写（本文写作期间 HEAD 由 `eb79b7e` 前进到 `488eade`，且工作树陆续出现 #10 的 `docs/catchup-release-chain.md`、#12 的 `tests/fuzz/`＋`CMakeLists.txt` 在途改动）。这是节奏落地的第一风险，§4.4 第 1 项为硬要求。
- **zstd 档缺覆盖**：README 记本机 `0 zstd / 21 raw`＝压缩存储路径从未被真实站点验证过；触发集 4.1 第 4 行的全量复跑须补此档（待核：本轮 macOS 是否有 zstd）。
- **子页相对路径 404** 限制仍在（站点全根绝对路径故不受影响）——若未来有应用用相对路径，这是框架面缺口，不属本探针可修。
- **待核**：`dl.xiaotu.online` 的 CORS `null` 来源规则是否仍生效（README 记 2026-12-02 已解决＋9 行校准恢复）；本轮 `selftest-report.json` 的相位记录未直接含清单行状态字段，需下一轮复跑补采。
- **待核**：b 的代价（真实站点栈零自动回归）能否被接受，最有力的反证是「下一次 §4.1 触发的提交是否真有人重跑」。若连续两轮未执行，应改判 1a 并另立 WP。
