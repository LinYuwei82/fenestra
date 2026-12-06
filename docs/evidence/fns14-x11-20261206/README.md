# fenestra #14 站点外壳 X11/GTK 面证据（Debian13，2026-12-05 23:56 – 12-06 00:08 CST）

外壳仓＝`site` 分支 `fenestra-desktop`。本轮构建的源码均为 `git archive` 出的干净树，未使用
任何在途工作树；建树目录隔离在 `~/fns14-x11/`，未碰该机其他检出。

| 项 | 值 |
| --- | --- |
| fenestra | `32c533ef62aa9e2dfbdf4fdc15af948764dafd4c`（archive sha256 `e92bc63f6b2c7bbc05a95c74653da82d4df1b4cd16b1b4c333f6f36287c6be4d`） |
| site | `b2bc0ae4e608e93c493f89eedf9e5c19b9f2db2f`（archive sha256 `d957e05dc589d2be81bc98f94a43d2d1125d7ee2c31163c7cde5dab2539f5e6f`） |
| `desktop/src/main.cpp` | 落盘后文件 sha256 `f5e8f32f8a21c0d068b82dbffaede6e824c3756ae81dfb6c8ebe80c5aafc0e0f`＝Windows 档同一 blob（`b2bc0ae` 相对 `b144095` 只改 `desktop/README.md`）⇒ 两档源码面一致 |
| 本机 | Debian 13 / Linux 6.12.115+deb13.1-amd64，g++ 14.2.0，cmake 3.31.6（无 ninja，走 Makefiles），GTK 3.24.49，webkit2gtk-4.1 **2.54.3** |
| 建树目录 | `~/fns14-x11/{fenestra,site}` ＋ `~/fns14-x11/build-x11` |
| 产物 | `~/fns14-x11/build-x11/xiaotu-site`（2060128 字节），`fns_platform_x11` 静态库随主链接 |
| 图形面 | **Xvfb :98/:97（1440x900x24，无窗口管理器）**，`WEBKIT_DISABLE_COMPOSITING_MODE=1`＋`WEBKIT_DISABLE_DMABUF_RENDERER=1` ⇒ 档位＝虚拟 X 服务，非物理桌面 |
| embed 档 | `fns embed` 走缺省 zstd 档：`manifest: 17 zstd / 4 raw`（`x11-cmake-build.log:152`；配置侧 `x11-cmake-configure.log:14`＝`zstd asset compression enabled`）＝**与 macOS 同档、可与 macOS 横比**；Windows 档是 `0 zstd / 21 raw`，不可横比 |

## 五档判据（四相位自测四档 + 点击探针）

| 档 | 命令要点 | 结果 |
| --- | --- | --- |
| 金路 | `xiaotu-site --selftest`，`FNS_PROBE_TIMEOUT_MS=300000` | exit **0**、16s，`phases=4 rejected=0 timed_out=0 unexpected_failure=0 not_found_nav_failed=0`，报告 4788 字节 → `x11-run1-gold-300s.*` |
| 缺省预算 | 同金路，不设 `FNS_PROBE_TIMEOUT_MS`（90s 看门狗） | exit **0**、13s，报告与金路**逐字节相同**（`7d64f03c…`）→ `x11-run2-default90s.*`。＝X11 面无 Win200 那种 90s 撞线（该机外链走直连，无代理） |
| 看门狗变异 | `FNS_PROBE_TIMEOUT_MS=3000` / `=8000` | 3s：exit **2**、`phases=0 timed_out=1`，部分报告 366 字节 → `x11-run3-timeout-3s.*`；8s：exit **2**、`phases=1 timed_out=1`，部分报告 1437 字节 → `x11-run4-partial-8s.*`。两档都验到"回执缺席＝红＋报告照落盘" |
| 注入非法消息 | 页内每相位在真回执之后追加裸 JSON 与 `fns-probe:9:` 各一条（X11 形状桩 `x11-inject-stub-main.cpp`，注入走页内 `send()` 双通道助手） | exit **0**、`phases=4 rejected=8`，四条 `phase` 行＋`urlPolicy` 与金路**逐位相同**（`head -5` 两侧同 sha `485c4cef…`），报告内 `INJECTED` 命中 **0** → `x11-run15-inject-300s.*`。＝与 macOS 面的 `rejected=8` 同数，Windows 面是 6（退出竞态少投 2 条），X11 面 8 条全投达 |
| 注入桩形状反向锚 | 直接把 Windows 归档桩 `win200-inject-stub-main.cpp` 原样搬到 X11 建树 | exit 0、`phases=4` 但 **`rejected=0`**，报告与金路**逐字节相同**（`7d64f03c…`）。根因＝该桩两条注入写死 `window.chrome.webview.postMessage`，WebKitGTK 侧该对象不存在＝**注入根本没送达宿主**，不是守卫漏收。故跨平台搬注入桩必须换通道，否则得到一条永绿假判据 → `x11-run16-inject-winstub-verbatim.*` |
| 点击探针 | `--click-probe`，驱动＝`xdotool` 合成 X 指针事件（非物理鼠标） | 修复前 exit **2**、`clicked=0 timed_out=1`（**不可判定**，见下节）→ `x11-run5/6/7/12/13-*`；单行布局修复后 exit **0**、`clicked=1 second_nav=0 stayed_on_app=1 conclusive=1`，4s，两轮复现 → `x11-run9-*`／`x11-run14-*` |

`--selftest` 的 4788 字节报告与 macOS 金路（5154 字节）逐字段对齐后，只有三处不同，三处同因：

| 字段 | macOS `488eade` | Win200 `b144095` | **X11 本轮** |
| --- | --- | --- | --- |
| `notFoundStatus` | 404 | 404 | **200** |
| `notFoundContentType` | `text/html` | `text/html` | **null** |
| `fetch["/assets/css/site.css"]` | `200 text/css` | `200 text/css` | **`"200 "`（无 Content-Type）** |
| `notFoundUsesSitePage` | true | true | true（回退到 404 页这件事本身三平台一致） |
| `externalFetch` | `error: Load failed` | `error: Failed to fetch`（该机代理，环境红） | `error: Load failed`（＝跨源无 ACAO 被拒，同 macOS 语义） |
| `externalFetchNoCors` | `opaque` | `opaque`（代理档不可复现） | **`opaque`** |
| `violations` | `script-src-elem blocked inline` | 同 | 同 |
| `urlPolicy` 7 项 | 逐位相同 | 逐位相同 | 逐位相同 |

⇒ **X11 面 CSP／导航策略／404 回退内容判定与 macOS 一致**，差异集中在"自定义 scheme 响应的
状态码与响应头回传"，属平台层实现分歧（不是本轮回归）。

## 发现一（真产品红）：X11 webview 纵向分配塌成 1 像素，页面收不到任何指针事件

现象链（逐档留痕）：

1. 点击探针 `ready` 回执正常（页内 JS 跑得通），但按页面坐标 `150,80` 合成的真实 X 按钮事件
   **一个都没进渲染层**：`clicked=0`、看门狗 30s 超时、exit 2（`x11-run5-*`）。
2. 排除焦点/层叠因素：`xwininfo` 显示 toplevel `Map State: IsViewable`、1280x800+0+0、无 override-redirect，
   驱动先 `windowfocus`＋`windowraise` 再逐坐标试 `150,80`／`150,126`／`640,400`，`mousedown`/`mouseup`
   分投并留 0.4s，仍 `clicked=0`（`x11-run6-clickprobe-focusraise-*`）。指针落位已由
   `xdotool getmouselocation` 逐次核对。
3. 插桩副本（`x11-clickprobe-diag-main.cpp`，只在构建树里改，跑完已还原）在 `ready` 负载里回传页面几何：
   `innerWidth: 1280, **innerHeight: 1**, elemAt: null, hasFocus: true`（`x11-run13-*.click-probe.json`）。
   `elemAt=null`＝探针坐标处 `document.elementFromPoint` 取不到元素＝**命中测试区只有 1 像素高**。
   同档 `rejected=1`＝页内自打 `link.click()`（`isTrusted:false`）的回执正常送达＝**消息通道与宿主守卫都工作，
   死的是输入面**，不是协议。
4. 原生侧独立佐证：`xwininfo -root -tree` 里 toplevel 1280x800 的唯一子窗是 **`1x1+-1+-1`**
   （`x11-run8-wininfo-tree.txt`）。
   > （2026-12-06 #27 修法轮勘正）该子窗实测 `Class: InputOnly`＝WebKitGTK 常驻辅助窗（IME/表面助手），
   > 修复前后都存在、不随 webview 分配变化（`fns27-x11-20261206/l2-run2b-wininfo-detail.txt`）＝
   > **本 webkit 版本上子窗几何不是有效判别器**；主判别以上方第 3 条页内 `innerHeight`＋点击回执为准。
   > 本条当时与修复态仍同向（修复后档 `l2-run2b` toplevel `IsViewable` 同值），不推翻结论，只降格佐证层级。
5. 源码根因：`src/platform/linux/x11_window.h:25` 建的是**竖向** `GtkBox`（`box_`）作为 `content()`，
   而 `src/platform/linux/x11_webview.cpp:37` 用 `gtk_container_add()` 往里塞 webview。GTK3 对
   `GtkBox` 调 `gtk_container_add` 等价 `gtk_box_pack_start(box, child, FALSE, FALSE, 0)`＝
   **expand=FALSE**：竖向盒里子项横向铺满（1280）、纵向只给最小请求（1）。宽度对、高度塌，与第 3 步实测完全吻合。
6. 变异反向锚（`x11-webview-fill-height-mutation.patch`，整份变异副本 `x11_webview.cpp.mutated-full-copy`，
   原子脚本 `x11-mutate-run-revert-atomic.sh`）：把该行换成
   `gtk_box_pack_start(GTK_BOX(container), web_, TRUE, TRUE, 0)` 重编后，点击探针两轮均
   exit **0**／`clicked=1`／`stayed_on_app=1`／`conclusive=1`（`x11-run9-*`、`x11-run14-*`）。
   还原后 `x11_webview.cpp` sha 回到 `4e8518ddc41c282388901f9762063c064847be277e69f6b5997595f49fe38365`
   ＝仓库该文件原值，重编后金路报告与 `x11-run1` **逐字节相同**（`7d64f03c…`，`x11-run10-reverted-gold.*`）。

**本笔不改产品码**：修法（`pack_start(..., TRUE, TRUE, 0)` 或等价 `hexpand`＋`vexpand`＋`GTK_ALIGN_FILL`）
已验证可行，但需要独立一笔＋回归＋真桌面复验，等裁决另开。同因连带影响面＝Linux 上任何
`make_x11_platform()`＋`create_webview()` 的应用；此前 Debian Xvfb 截图全白（#19 档）至少有 1 像素
内容带这个合理解释，**该档结论应据此复核**（不在此处翻案，另议）。

## 发现二：X11 面 `target="_blank"` 外链被静默丢弃（既不转发系统浏览器也不二次导航）

`x11_webview.cpp:140-162` 的 `decide-policy` 只处理
`WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION`，其他类型直接 `return FALSE`；构造函数里也**没有**
`create` 信号处理。于是 `_blank` 走 WebKitGTK 默认 `create`（无处理者＝不建视图）⇒ 导航被丢。
实测（修复布局后）：`clicked=1`、`secondNavigation=false`、`final.href` 仍是 `app://localhost/index.html`、
日志里**没有** `navigation.intercepted` 行（`x11-run14-*.log` 只有 `runtime.initialized`）。
同窗口导航到外链则正常拦截并交系统浏览器（`g_app_info_launch_default_for_uri`，urlPolicy 7 项判定三平台逐位一致）。

⇒ 这就是 #15 决策点 2 要的"Windows/X11 转发实现差异"答案的一半：**X11 缺 `NEW_WINDOW_ACTION`／`create`
分支**，Windows 面走 `NewWindowRequested`。另半边（真物理鼠标）见"未覆盖"。

## 平台 API 边界（为发现一的修法与状态码问题定档）

本轮在**该机头文件**上实测（`pkg-config --variable=includedir webkit2gtk-4.1`，webkit2gtk-4.1 2.54.3）：

- `webkit_uri_scheme_request_finish_with_response()` 存在，但 **`webkit_uri_response_new()` 不在公有头里**，
  `WebKitURIResponse` 只有 `get_*`（含 `get_status_code`）没有 setter
  ⇒ 自定义 scheme 响应**无法**带 404 状态码，也解释不了 JS 侧空 Content-Type。所以
  `notFoundStatus=200`／`Content-Type 缺失`是 WebKitGTK 侧的 API 边界，不是 `on_uri_scheme` 写漏
  （该函数确实把 `text/html` 传给了 `finish()`，见 `x11_webview.cpp:216-221`）。
- `WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION` 在枚举里存在（`WebKitPolicyDecision.h`）
  ⇒ 发现二有可落地的处理点，不依赖私有 API。

## 文件清单

逐档原件（`.log`＝宿主 stdout＋结构化诊断行原件；`-exit.txt`＝退出码/耗时/参数/env；`-driver.txt`＝驱动侧
窗口几何与点击落位记录；`.report.json`／`.click-*.json`＝报告原件）。多档日志内容相同者 sha 亦相同，
保留是为逐档留痕，表中已标明。

- `x11-run1-gold-300s.*`／`x11-run2-default90s.*`／`x11-run10-reverted-gold.*`：金路、缺省预算、还原后金路。
- `x11-run3-timeout-3s.*`／`x11-run4-partial-8s.*`：看门狗变异两档。
- `x11-run5-clickprobe.*`／`x11-run6-clickprobe-focusraise.*`：修复前点击探针（含 focus/raise 与多坐标重试）。
- `x11-run7-clickprobe-diag.log`／`x11-run13-diag-ready-payload.*`：插桩副本档（`innerHeight: 1` 与 `elemAt: null` 原件）。
- `x11-run8-plain.log`／`x11-run8-wininfo-tree.txt`：原生窗口树（`1x1+-1+-1` 子窗）原件。
- `x11-run9-clickprobe-mutated.*`／`x11-run14-clickprobe-mutated-recheck.*`：单行布局修复后的绿档两轮（含 click-report/click-probe 原件）。
- `x11-clickprobe-diag-main.cpp`：插桩用 `main.cpp` 变异副本（相对 `b2bc0ae` 只动 `kClickProbeScript`：
  `pointerdown`/`mouseover` 回执、`link.click()` 自打控制、`ready` 负载加页面几何字段），跑完已还原。
- `x11-run15-inject-300s.*`／`x11-inject-stub-main.cpp`／`x11-inject-stub-apply.sh`：注入档（`rejected=8`）与 X11 形状桩、施加脚本。
- `x11-run16-inject-winstub-verbatim.*`：把 Windows 归档桩原样搬来跑的**形状反向锚**（`rejected=0`＝注入没送达）。
- `x11_webview.cpp.mutated-full-copy`／`x11-webview-fill-height-mutation.patch`：发现一的变异原件与差分。
- `x11-mutate-run-revert-atomic.sh`：变异→重编→跑档→取原件→还原→重编→核 sha 的原子脚本。
- `x11-case-runner.sh`／`x11-click-driver.sh`／`x11-click-driver-focusraise.sh`：复跑配方（Xvfb＋env＋坐标推导）。
- `x11-cmake-configure.log`：配置日志（第 14 行 `zstd asset compression enabled`、第 15-16 行 X11 后端特性判定）。
- `x11-cmake-build.log`：全量构建日志（158 行，第 152 行 `fns: manifest: 17 zstd / 4 raw`＝zstd 档原件）。

## 未覆盖 / 不可判定项

1. **物理鼠标点击**未做：本轮 `clicked=1` 全靠 `xdotool` 合成 X 指针事件（`XTEST`，非真实 HID），
   且只在变异树上成立。#15 决策点 2 的"真人点击"硬要求**未满足**，需真桌面（该机 `:0` 是 XFCE，
   但 xauth 未授权 ⇒ ssh 侧不可用）或 UU 远程到场。
2. **真桌面合成器下的观感/尺寸**未验：Xvfb 无 WM，无装饰、无合成器；发现一的 1px 分配是否在有 WM
   的会话里同样出现，**逻辑上应同样出现（GTK 自己分配子项尺寸，与 WM 无关），但未实测**。
3. 截图通道仍不可用（Xvfb 下全白，与 #19 档一致），故本轮判据全部走日志行／报告 JSON／退出码／
   原生窗口树四类硬证据，**没有像素证据**。
4. 站点页级多窗转发（页面内开第二个应用窗）不属本轮范围，且该缺口在 #8 另有跟踪。
5. 未跑 `fns` 打包链（本轮是开发态 `cmake --build`），发布态 DMG/zip/AppImage 内的 X11 面另议。

## 逐件 sha256（62 件；本 README 不计，因其写完即定稿）

```
9dc0b17d887fab9f2e2c6f9ece30d8282ff13e707256874ca8ee83fc554cb2bd  x11-case-runner.sh
80f3c1b03582beedffab294cf03c60bbfa25742886575f8b4ba8ec9e4e8dd132  x11-click-driver-focusraise.sh
479eacb9c8c0f0522a2084f2c6191192cd3ca693efcd517a71698c71f025469d  x11-click-driver.sh
b94f125b9a0842fb5ee32ee15108b81efde308388a54f627f997631e900e2449  x11-clickprobe-diag-main.cpp
b4c0f48aeb12517afa4118bd83c577c7a893d6eab489305afdeb1558ca5aa8ec  x11-cmake-build.log
dab872aa931d1045daf9ef8ce0689071100f35d17ecbdd139846218adb178bc0  x11-cmake-configure.log
d550e59a79d2d90db621afb5c3dc580beabb48cc807f7d4f4c9499aa2940e44e  x11-inject-stub-apply.sh
bbd405a85d460e6b21616c537dd65ff748cdfc865d2eba133af0a6c6e894fa62  x11-inject-stub-main.cpp
a10e08eb7f50b36f8b71ca54bd5ecf8d52dfab0bff16c9fd45b7c6fade5da22b  x11-mutate-run-revert-atomic.sh
4cc98619abd450bb5e1d996d815e2db313400a386964d774d261ab970266e79c  x11-run1-gold-300s-exit.txt
829014769a61088b8fc1d309bf6aa68e137547f19ec01f15a5b396bf62dc649b  x11-run1-gold-300s.log
7d64f03cb81b8b2715ca81fe830a16f639925e61a0d0d4283cd9b76e5357bf43  x11-run1-gold-300s.report.json
3aeecd7cc756142d90b70aac4dbdef1ecf71e183e5145299dac7a7a62489e37d  x11-run10-reverted-gold-exit.txt
829014769a61088b8fc1d309bf6aa68e137547f19ec01f15a5b396bf62dc649b  x11-run10-reverted-gold.log
7d64f03cb81b8b2715ca81fe830a16f639925e61a0d0d4283cd9b76e5357bf43  x11-run10-reverted-gold.report.json
9362d49565618221b01c1400f7694dd39b8f7a11a7137825466dd7ec6385e4d4  x11-run12-clickprobe-pristine-recheck-driver.txt
53c4fb81a6485fa3c2c73ba94b52311b7306bba1b752349184d612344de8cfbd  x11-run12-clickprobe-pristine-recheck-exit.txt
848415d54270484df32f1019c2d78705a52b547bbde7444e54fb3717df85c5af  x11-run12-clickprobe-pristine-recheck.click-probe.json
d95c8f8589d91d5cf6c8ef88ea42c4db9ce0cca58424f40c13da838e7b776282  x11-run12-clickprobe-pristine-recheck.click-report.json
2ffbcabba874e94c3b19497dfd19f99dc9d624ed1aee44d808bf2f47b1910116  x11-run12-clickprobe-pristine-recheck.log
9362d49565618221b01c1400f7694dd39b8f7a11a7137825466dd7ec6385e4d4  x11-run13-diag-ready-payload-driver.txt
53c4fb81a6485fa3c2c73ba94b52311b7306bba1b752349184d612344de8cfbd  x11-run13-diag-ready-payload-exit.txt
bbf813e6493a563da14f33f255c7275645e85d9883acb95bd83f0eb5cbaab942  x11-run13-diag-ready-payload.click-probe.json
29be67258494f202d9e7280fb5d71fa720e22febbca0e2a5bcd12676f1ef091f  x11-run13-diag-ready-payload.click-report.json
d7edeb3db6a91180e91412aebbb0c5b9dd41b8a421f2f7031092d11548da3924  x11-run13-diag-ready-payload.log
9362d49565618221b01c1400f7694dd39b8f7a11a7137825466dd7ec6385e4d4  x11-run14-clickprobe-mutated-recheck-driver.txt
f001859e1cb039b47616f968e8abf01b3d7027a8dbea89f46b3c7133e0bbfb69  x11-run14-clickprobe-mutated-recheck-exit.txt
2f7c7faf24febcb272324c3d0d57338c216d0142514a1deeefa43ad2deb5e6f7  x11-run14-clickprobe-mutated-recheck-stdout.txt
848415d54270484df32f1019c2d78705a52b547bbde7444e54fb3717df85c5af  x11-run14-clickprobe-mutated-recheck.click-probe.json
16ae1bf0d856856137250d462da75b699ad0702644597f1412361f88bdf7b3e9  x11-run14-clickprobe-mutated-recheck.click-report.json
a69b4c4ba01ca1350c1f0020cf73b1a6fd5b803a52ec8c49d5033a5634db171f  x11-run14-clickprobe-mutated-recheck.log
366dfc90d02323b9df4732d0a034613639456870150e1c6186473da832c1478a  x11-run15-inject-300s-exit.txt
d0a87716d924ab55c0ae135dcd0b240c7adf02493ebee7b6a82d020ea45d35b5  x11-run15-inject-300s.log
8fa803309fdb168344b5c8e14e6a6c16083dd1d1cb36e7dd4c6306880040827e  x11-run15-inject-300s.report.json
366dfc90d02323b9df4732d0a034613639456870150e1c6186473da832c1478a  x11-run16-inject-winstub-verbatim-exit.txt
829014769a61088b8fc1d309bf6aa68e137547f19ec01f15a5b396bf62dc649b  x11-run16-inject-winstub-verbatim.log
7d64f03cb81b8b2715ca81fe830a16f639925e61a0d0d4283cd9b76e5357bf43  x11-run16-inject-winstub-verbatim.report.json
3aeecd7cc756142d90b70aac4dbdef1ecf71e183e5145299dac7a7a62489e37d  x11-run2-default90s-exit.txt
829014769a61088b8fc1d309bf6aa68e137547f19ec01f15a5b396bf62dc649b  x11-run2-default90s.log
7d64f03cb81b8b2715ca81fe830a16f639925e61a0d0d4283cd9b76e5357bf43  x11-run2-default90s.report.json
05941d643b4dbacd12ff3b4e3abdafe4868957e19ee24c1ec078a47a50954041  x11-run3-timeout-3s-exit.txt
3548d208098e874a5079417d4445286b0ab8d2386c74914cfd50bcde5b614ff0  x11-run3-timeout-3s.log
5515ad032cac72558789e065a1da28edf7994fdbed4146737631f51d898f7d3d  x11-run3-timeout-3s.report.json
124b6d967046516f473a4637ed8540441732c9448c003208c6f9ec024c9b7b24  x11-run4-partial-8s-exit.txt
5d98ae87240c4b8d4ea06c5cd9d87ed259e25c0b0e6d1e871cf674d8bc896f46  x11-run4-partial-8s.log
7b67922d5ac330d7000e7266a87108c5626c4207d0ad6fda7f223ac809d6782a  x11-run4-partial-8s.report.json
9362d49565618221b01c1400f7694dd39b8f7a11a7137825466dd7ec6385e4d4  x11-run5-clickprobe-driver.txt
53c4fb81a6485fa3c2c73ba94b52311b7306bba1b752349184d612344de8cfbd  x11-run5-clickprobe-exit.txt
2ffbcabba874e94c3b19497dfd19f99dc9d624ed1aee44d808bf2f47b1910116  x11-run5-clickprobe.log
cdac3b8781eabeaa4ad6170be7d1553bc660888ec60cb8471c80ab5190e747a0  x11-run6-clickprobe-focusraise-driver.txt
1aaecb8c2c82b3e98797b7dd951827dab65b23ea8014d2528161044a682b1e70  x11-run6-clickprobe-focusraise-exit.txt
2ffbcabba874e94c3b19497dfd19f99dc9d624ed1aee44d808bf2f47b1910116  x11-run6-clickprobe-focusraise.log
9362d49565618221b01c1400f7694dd39b8f7a11a7137825466dd7ec6385e4d4  x11-run7-clickprobe-diag-driver.txt
53c4fb81a6485fa3c2c73ba94b52311b7306bba1b752349184d612344de8cfbd  x11-run7-clickprobe-diag-exit.txt
d7edeb3db6a91180e91412aebbb0c5b9dd41b8a421f2f7031092d11548da3924  x11-run7-clickprobe-diag.log
34f2dce58b2698f887db2edb1bc443c3830d451b8842b8f844db3d9da6d84026  x11-run8-plain.log
c1e359955c7502cf320d6f001a7c5831cf7d4696bffa41ee452feb82b4c67204  x11-run8-wininfo-tree.txt
9362d49565618221b01c1400f7694dd39b8f7a11a7137825466dd7ec6385e4d4  x11-run9-clickprobe-mutated-driver.txt
f001859e1cb039b47616f968e8abf01b3d7027a8dbea89f46b3c7133e0bbfb69  x11-run9-clickprobe-mutated-exit.txt
a69b4c4ba01ca1350c1f0020cf73b1a6fd5b803a52ec8c49d5033a5634db171f  x11-run9-clickprobe-mutated.log
2c8cfe4df58546ff5bbcdca89ae7fbc2f8c8429dcaa504a6f70aa47e1ad5d50a  x11-webview-fill-height-mutation.patch
ab28cf93b8650a2b8962259a89d5462611563764c298e82cde5a9b9b59aefd34  x11_webview.cpp.mutated-full-copy
```
