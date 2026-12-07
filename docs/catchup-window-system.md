# 高频窗口与系统集成能力设计（fenestra#8 追赶项 A）

> 状态：**已采纳（2026-12-05 午后，交付轮批量词「把没完工的按优先顺序全做了」；四裁决点按本稿建议案落定＝A② post 收口／B① 安装器卸载段＋回读真状态／C② 框架读写＋应用给路径（较会话早期呈报的「序列化钩子」方案翻案——装配期 restore 早于前端就绪、应用侧 IPC 拿不到该时序，钩子不可行）／D② 显式 drag_regions API）**。原「草案（未批准）」状态行保留作历史口径。行号锚点已对本会话读到的 main `488fc28` 源码逐条复核；未核实项标「待核」。体例对齐 `docs/window-lifetime-quit.md` / `docs/fs-write-guard.md` / `docs/about-window-win-dual-dpi.md`。
> issue 复核注记（silent updater 检测侧）：按名检索 `wake_for_updates` / `update_now` / `fns:check-updates` 在 fenestra 与 mdpad 两仓工作树均未命中；注记所指 `5ec8df8` 实为 **mdpad** 的 docs 笔（残差⑥/⑦台账回填，正文含「可注入状态回归半边已归 fenestra#8」），两仓实际检测侧落面＝mdpad 应用层 `update_check` 命令（mdpad `src/commands.cpp:190`）＋fenestra `Updater::check_now()`（`updater/include/fns/updater/updater.h@654efc2:87`）。检测侧不属本稿范围，仅如实引用；注记与仓内检索的出入留关账对账（待核）。

## 1. 目标与边界

**目标（四块各一句）**：全局快捷键＝框架级注册/注销＋命中回调进事件循环（注册即生效、注销即失效）；开机自启＝跨平台开关＋查询回读真状态＋卸载不留残余；窗口状态持久化＝位置/尺寸/最大化按窗存取、拔屏后 clamp 回可用显示器；无边框窗口＝去装饰＋可声明拖拽区＋透明/镂空降级可控。

**设计口径一句话**：四块全按 `Platform` 可选能力既有体例扩（默认 `NotSupported`/false，真实后端按平台覆盖，无头/占位零破坏，`platform.h:169-219`），回调与命令一律走 #18② 的 Main marshaling 收口（`src/kernel/command.cpp:147-162`，提交 `144e260`），内置 IPC 命令沿用点分命名。**裁决点四个**（各块一个，正文 §3）：A 热键回调线程面；B 自启卸载清理载体；C 窗口状态存储归属；D 拖拽区 API 形态——批准前需用户裁定，写法照 `docs/about-window-win-dual-dpi.md:48`。

**边界（不做）**：不做 Wayland（Linux 口径＝X11）；不做 macOS 沙盒/App Store 合规承诺；自启不带 UI 设置页（开关归应用自持）；不做无边框标题栏前端组件（UI 归应用）；不做热键抢占自动仲裁（冲突回错误，应用决定）；不改 mdpad（showcase 接线落 mdpad 仓独立账）。

## 2. 现状盘点（证据，对 main `488fc28` 复核）

| 事实 | 锚点 |
| ---- | ---- |
| `WindowOptions` 仅 `title/width/height/resizable`（无位置/无边框/透明）；`Window` 面＝生命周期＋`client_size()` 只读客户区，**无 set_bounds/位置读回/最大化态** | `include/fns/kernel/window.h:13-18`、`:27-58`（client_size :38） |
| 全仓检索 `RegisterHotKey`/`CGEventTap`/`XGrabKey`/`SMAppService`/`autostart`/`WS_EX_LAYERED`/`-webkit-app-region` 均零命中＝热键、自启、无边框/透明全空白 | 本会话 grep（main `488fc28`） |
| `MonitorInfo{x,y,width,height,primary}`＋`list_monitors()` 三后端已有，但几何＝**全屏而非工作区**（Win 取 `rcMonitor`，未取 work area） | `include/fns/kernel/system.h:30-39`；`src/kernel/system.cpp:126-138`（rcMonitor :131）、`:162`（Win）、`:177`（mac CGDisplayBounds）、`:197-229`（X11 XRR CRTC） |
| `StateStore`（JSON＋临时文件原子替换、load 非法回 false 不动内存）已在主干且除测试外**无内核消费者**；错误模型＝`Status` 八值（`Conflict` 按「追加末尾」纪律入枚举）——框架无 `docs/error-handling.md`，口径散在 api.md §2 | `include/fns/kernel/state.h:12-27`；`include/fns/kernel/status.h:12-21`；`docs/api.md:28` 起；mdpad 自造 `state.json`（mdpad `src/commands.cpp:45` 域） |
| Main 命令跨线程 marshaling 已统一（#18②）：非 UI 线程 invoke＝`platform->post`＋同步等；`set_runtime` 已挂 `Platform*` 作判据；`running_on_ui_thread()` 默认 true 体例 | `command.cpp:147-162`；`command.h:97/:135`；`runtime.cpp:91`；`platform.h:142/:147` |
| 三后端建窗入口＋Win 外框反推 `AdjustWindowRectExForDpi(..., GetDpiForSystem())`，样式硬编码 `WS_OVERLAPPEDWINDOW`＝无边框插桩点 | `win32_platform.cpp:59`；`cocoa_platform.mm:250`；`x11_platform_gtk.cpp:37`；`win32_window.h:317-333`（style :319、DPI :328） |
| 内置 IPC 命令面＝点分（`fs.read/write/write_atomic/stat/list`、`window.self_info/close/set_dirty`、`app.quit`、`about.*`，后四者 exec_on=Main）；**无 `window.open`**（多窗由应用层注册，mdpad cmdgen 线名 snake_case、capability 点分）；事件主题＝点分串经 `deliver_topic` 回传前端 | `fs_commands.cpp:176-192`；`runtime_window.cpp:59-108`；`runtime_about.cpp:42/:58`；mdpad `mdpad/generated/command_registry.gen.cpp:216-225`、`src/main.cpp:159`；`event.h:17-31`、`docs/api.md:545` |
| 契约测试体例＝每能力独立 `tests/<name>_test.cpp`＋CMake 双注册（500 行闸门拆文件），子项目消费默认 OFF（提交 `a2aec74`），变异必红判据写法先例；capability-matrix 总览矩阵**无**热键/自启/窗口状态/无边框行（空白即现状）、#8 已入追赶项索引、§3 现有 §3.1–§3.11，落地后须按 §1 状态口径回写总览与各条目 | `CMakeLists.txt:115-124`（option :120/:122）、`:657-662`；`tests/main_thread_dispatch_test.cpp:1-4`；`docs/about-window-win-dual-dpi.md:60`；`docs/capability-matrix.md:74-87`、`:512`、`:518`、`:90-333` |
| 客户区物理像素 DPI 契约（#18 §4）＋awareness 混读禁令——本稿拖拽区坐标与状态存取一律沿用 | `docs/about-window-win-dual-dpi.md:54-55`；`win32_window.h:323-328` |

## 3. 方案

### 3.1 全局快捷键

```cpp
// include/fns/kernel/hotkey.h（新头）。Platform 追加（可选能力体例）：
virtual bool hotkey_supported() const { return false; }
virtual Status register_hotkey(std::string_view id, std::string_view combo,  // "Ctrl+Alt+M" 文本形归一化
                               std::function<void()> on_hit);               // 重注册＝替换；被占＝Conflict＋detail
virtual bool unregister_hotkey(std::string_view id);                        // 注销即失效，幂等
// IPC：hotkey.register / hotkey.unregister / hotkey.list（内置命令，exec_on=Main，capability 同名）
// 事件：hotkey.pressed payload {"id":"...","combo":"..."}（deliver_topic 广播，应用按 id 分流）
```

平台映射：Win32＝`RegisterHotKey` 绑消息窗＋`WM_HOTKEY` 转回调；mac＝`CGEventTapCreate`（session tap，KeyDown+flags 组合判定，tap source 挂主 runloop）；X11＝`XGrabKey`（LockMask/Mod2 修饰 4 变体）＋`gtk_main` 事件循环分发 KeyPress；Wayland＝`hotkey_supported()=false`。**裁决点 A（回调线程面）**：备选①平台原生线程直触发（应用自 post）；建议②＝框架回调入口统一经 `platform().post` 切 UI 线程再触发（与 `command.cpp:147-162` 同型，IPC 命令路径天然复用）——三端原生触发线程各异，统一契约才允许回调里直接碰窗口。生命周期纪律＝Runtime 析构前全量注销（照 `tray_` 析构顺序，`runtime.h:475-476`）；占用冲突复用 `Status::Conflict`（`status.h:10-11` 语义需文档同步扩为「资源被占」）。

### 3.2 开机自启

```cpp
virtual bool autostart_supported() const { return false; }
virtual Status set_autostart(bool enable, std::string_view extra_args = {});  // 幂等；true＝覆盖写
virtual std::optional<bool> autostart_enabled() const;                        // 回读注册表/文件真状态
// IPC：app.autostart_set {"enable":bool,"args":"..."} / app.autostart_get → {"enabled":bool}（Main）
```

平台映射：Win＝`HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 值名＝app_id、数据＝exe 全路径＋args；mac＝`SMAppService.mainApp` register/unregister（**macOS 13+；12 及以下 NotSupported 或 legacy 备选＝待核**；调用须主线程，归 Main 收口同纪律）；Linux＝`~/.config/autostart/<app_id>.desktop`（XDG，`Terminal=false`，复用 StateStore 同款临时文件原子替换）。**裁决点 B（卸载清理载体）**：备选①框架给 `set_autostart(false)`＋文档指引安装器卸载段调用（NSIS 卸载段删 Run 键/.desktop）；备选②框架退出/崩溃钩子自检清。不选②：正常升级重启会误删。判据＝卸载后 `app.autostart_get` 回 false 且注册表/autostart 目录零残留。查询必须回读真状态而非内存缓存（用户手动删/系统设置关，路径全要如实反映）。

### 3.3 窗口状态持久化

```cpp
struct WindowState { int x, y, width, height; bool maximized; int version = 1; };  // 物理像素，#18 §4 契约
// Window 追加：get_state() / apply_state(const WindowState&)（apply 入口先 clamp 再 Move/Resize，跨 DPI 按目标屏反推）
// Runtime：RuntimeConfig.window_state_file（空＝关闭）＋restore_on_start；装配序＝create_window 后逐窗 apply
// IPC：window.get_state / window.apply_state（Main）；事件 window.state_restored {"index":N,"clamped":bool}
```

**裁决点 C（存储归属）**：备选①框架黑盒固定 userData 路径自动读写；建议②＝框架自带读写但**文件路径由应用给**（`RuntimeConfig.window_state_file`，内容＝框架 JSON、应用不解析），实现直接复用 `StateStore` 原子写＋load 容错（`state.h:12-27`）；备选③只给序列化钩子、读写归应用——不选③：restore 时机在装配期、早于前端就绪，应用侧 fs 命令走 IPC 拿不到这个时序。多显示器 clamp＝**Monitor 枚举＋work area 交集**：`list_monitors()` 三端已有但值为全屏几何（§2），需补 work area 字段（Win `SPI_GETWORKAREA`、mac `visibleFrame`、X11 `_NET_WORKAREA`——部分 WM 缺省，缺省退全屏，待核覆盖率）。判据：恢复矩形与任一 work area 交集 ≥ 标题栏可抓条（建议 ≥64px），否则平移主屏 work area 中央；坐标基准＝主屏原点锚定（跨平台稳定 monitor id 三端皆弱项，不做副屏 id 匹配）。损坏容错＝version 不符/解析失败整体回落默认＋`window.state_corrupted` 日志，绝不半应用。

### 3.4 无边框窗口＋拖拽区域＋透明/镂空

```cpp
// WindowOptions 追加：bool frameless = false; bool transparent = false;（默认值保现状）
virtual Status set_drag_regions(std::vector<Rect>);  // 物理像素矩形表（客户区坐标系）
virtual Status start_drag();                          // 前端 mousedown 兜底通道
// IPC：window.set_drag_regions / window.start_drag / window.maximize / window.unmaximize（Main）
```

平台映射：Win＝无边框＝`WS_POPUP|WS_THICKFRAME`（`win32_window.h:319` 按位裁剪）＋`WM_NCHITTEST` 用 drag_regions 判 HT 码；透明＝`WS_EX_LAYERED`＋DWM 下 WebView2 透明背景（无组合/RDP＝不透明回落）。mac＝borderless/`titlebarAppearsTransparent`＋`movableByWindowBackground`（WebView 吞事件时失效，须走 `start_drag`，实测待核）＋`opaque=false`。X11/GTK＝`gtk_window_set_decorated(false)`＋透明需合成器 RGBA visual（无合成器回落）。**裁决点 D（拖拽区形态）**：备选①CSS `-webkit-app-region` 兼容层；建议②＝显式 `set_drag_regions`/`start_drag` API＋绑定文档给前端换算示范。不选①：Chromium 私有特性、WKWebView/WebKitGTK 不识别（最新 trunk 支持度待核），且需框架注入解析脚本与 CSP 注入面纪律相悖；②是三端唯一都有原生对应物的公共子集。坐标一律**客户区物理像素**（前端 CSS px × `devicePixelRatio` 换算示例写进 api.md），避免第二套坐标系。

## 4. 阶段拆解与验收判据

**建议顺位 WP1→WP2→WP3→WP4**：WP1 纯增量、marshaling/析构纪律全有先例、风险面最小；WP2 体量最小但含 mac 线程/版本坑可快速独立收口；WP3 依赖 work area 字段扩展（动 `system.cpp` 既有三后端函数）；WP4 翻面最大（WindowOptions/建窗路径/三端透明语义各异）放最后、用前三笔契约测试网兜底。

- **WP1 热键**：`hotkey.h`＋Platform 三方法＋三后端＋内置命令三件＋`hotkey.pressed`。契约测试 `tests/hotkey_test.cpp`（记录式 FakePlatform 断言注册/注销/重注册序——先例 `tests/system_ui_test.cpp`）＋mac 真触试用例（本进程 tap 自投合成键事件→回调在 UI 线程且恰一次；无权限返回 77 跳过，照 `gtk_platform_lifetime_test` 形态，`docs/window-lifetime-quit.md:4`）。**变异必红**＝摘掉 post 收口则「回调线程＝UI 线程」断言翻红（写法照 `about-window-win-dual-dpi.md:60`）。真机档＝mac 本机物理桌面实按；Win200/H255 占用对撞（系统保留键另测）；Debian13 Xvfb grab＋xdotool 注入。文档回写＝api.md §5/§9＋capability-matrix 新增 §3.12 并按 `:518` 回写总览。
- **WP2 自启**：三方法＋`app.autostart_*`。契约测试 `tests/autostart_test.cpp`（Fake 回读＋幂等）。真机档＝H255 写 `HKCU\...\Run` 后 `reg query` 回读＋卸载段删键判据；mac SMAppService 注册后系统设置登录项读数（13+ 档；12 及以下按 NotSupported 如实分档）；Debian13 `.desktop` 内容断言＋会话实跑。文档回写＝api.md §9＋capability-matrix §3.13＋troubleshooting「开关与实际状态不一致」（企业策略场景）。
- **WP3 持久化**：`WindowState`＋get/apply＋work area 字段扩展＋装配期 restore。契约测试 `tests/window_state_test.cpp`（Fake 矩形回读；损坏 JSON→回落断言）＋clamp 纯函数表驱动单测（三端共用一段）。**拔屏真机判据方案**＝H255 双屏把主窗放副屏→禁用该输出（设备管理器，真人档）→重启应用→`GetWindowRect` 与 `SPI_GETWORKAREA` 交集断言窗口回主屏可抓区（PM 探针口径照 #18，禁 awareness 混读）；mac 系统设置镜像/拔出同型；Debian13 xrandr 离线一输出复跑。文档回写＝api.md §3/§4＋capability-matrix §3.14。
- **WP4 无边框**：两 option 字段＋三端 hit-test/decorated/透明实现＋四个内置命令。契约测试 `tests/window_frameless_test.cpp`（null/stub 后端默认值逐字节回归锚——不带新字段＝今日行为不变）＋hit-test 纯函数单测（矩形表→HT 码）。真机档＝Win200（老版本/RDP 不透明回落可观察不崩）；H255（DWM 透明＋缩放档）；mac 物理桌面拖拽/双击最大化；Debian13 Xvfb 去装饰＋无合成器回落。文档回写＝api.md §4＋capability-matrix §3.15＋getting-started showcase 锚。每 WP showcase＝mdpad 接线＋真机证据入 `docs/evidence/`（分仓分笔纪律照 `docs/fs-write-guard.md:129`）。

## 5. 风险

- **全局热键（抢占＋权限＋稳定性）**：三端「被占」形态各异（Win `ERROR_HOTKEY_ALREADY_REGISTERED`、X11 `BadAccess` 默认静默需 error handler 收、mac 无此态但权限缺失等效不可用），统一收敛 `Conflict`＋detail 三要素（占用者不可查、建议改 combo），不得静默失败；auto-repeat 去抖三端来源不同（tap repeat 标志／X11 重放／Win 系统直透），「一次实按一次回调」进 WP1 真机判据。mac 侧需辅助功能权限：未授权 `register_hotkey` 返回 `Forbidden`＋detail 指授权路径，绝不假装成功；tap 回调阻塞超时会**被系统自动禁用**——契约写死「tap 回调内禁止阻塞，重活走命令面」；被动/主动两 EventTapOption 的注入语义差异进 api.md。
- **自启被企业策略禁用**：HKCU Run 可被 GPO 清杀、mac MDM 可锁登录项、Linux 桌面可禁用 autostart——契约明写「set 成功≠系统一定拉起」，`autostart_enabled()` 一律回读真状态，UI 文案归应用。
- **透明窗降级**：Win 无 DWM 合成/远程桌面、mac 非 opaque 全链性能与文字渲染副作（待核）、Linux 无合成器——判据按「降级可观察＋不崩＋文档分档」，不承诺三端像素一致。
- **持久化损坏与漂移**：半写/版本不匹配/跨 DPI 跨缩放恢复＝尺寸语义漂移；DPI 变更后按创建时刻 DPI 反推的既有语义（`win32_window.h:323-328`）意味着跨屏 apply 需按目标屏重算外框——WP3 批准时补 `apply_state` DPI 换算细则。
- **X11 grab 与 Wayland 缺席**：XWayland 下 grab 语义不完整不可靠，Linux 口径＝原生 X11；Wayland 会话检测后 `hotkey_supported()=false`＋文档明写不做，避免「配置了没反应」的假支持。
- **追加字段回归面**：默认值全保现状（frameless/transparent=false、window_state_file 空＝关闭），既有测试逐字节不动为锚；`platform.h` 新增虚函数对 null/stub 后端零改动（默认实现体例，`platform.h:165-171` 注释即此纪律）。

## 6. WP3/WP4 落地状态（2026-12-05 夜，dated 追加）

- **WP3 已落码**：`window_state.h`/`window_state.cpp`（clamp 纯函数＋serialize/parse＋
  `Window::apply_state` 统一入口）、`runtime_window_state.cpp`（装配期 restore/关窗与
  退出快照/`window.get_state|apply_state` 命令）、`RuntimeConfig.window_state_file|
  restore_on_start`、`MonitorInfo.work_*` 三端填充（Win `rcWork`、mac `visibleFrame`
  经新 ObjC++ TU `system_monitors_macos.mm`、X11 `_NET_WORKAREA` 采信前与 CRTC 求交
  兜底）。§3.3 判据逐条对应；`apply_state` 的目标屏 DPI 反推细则（§5 尾注遗留）已落
  Win `monitor_dpi_for_point`＋`AdjustWindowRectExForDpi`（mac/X11 按各自口径两段近似，
  见后端注释）。
- **WP4 已落码**：`WindowOptions.frameless|transparent`、`window_frameless.h/.cpp`
  单一真源（`Rect`/`FramelessHit`/`hit_test_frameless`/`parse_drag_regions`）、
  `runtime_frameless.cpp` 四命令；Win `win32_frameless.*`、mac
  `cocoa_frameless_style.*`——**勘正：mac 采「透明标题栏＋全尺寸内容」形态，偏离
  §3.4 字面 borderless**（保 Cmd+W/菜单键路由，Tauri 同款；偏差随本笔进
  capability-matrix §3.15 与 troubleshooting）、X11 decorated/RGBA＋button-press
  hit-test。CSS px×devicePixelRatio 换算示例已按 §3.4 要求写进 api.md §5。
- **验证档（如实）**：mac 本机 ctest 88/88（含 `window_state` / `window_state_serialize`
  / `window_frameless` 三新用例）；变异必红两处＝hit-test 边框闸（还原前 8 FAIL）与
  超限截断接受（3 FAIL，`out` 快照不变＋size 双锚）；Debian13 x11 TU
  `-fsyntax-only` 全序绿（其中 `gtk_window_begin_resize` 误名由该序检翻红后修正）。
  §4 所列真机档（拔屏 clamp、透明回落观感、无边框拖拽/吸附实按）与 Win/mac/X11 行为
  CI 档均未跑——推送后按 per-job 复核，能力矩阵按「契约测试绿，非真机验收」记档。

## 7. 真机档执行结果（2026-12-05 深夜，dated 追加）

**驱动与同源**：`examples/system_showcase/main.cpp`（argv 六模式
`hotkey|autostart|state|frameless|focus|instance`，判据行 `SHOWCASE <TAG>` 落 stdout、
框架 JSONL 落 stderr；**故意不注册 ctest**，由剧本调用）。三平台同一份源码
（git 工作树 tar 同步，`main.cpp` sha256 前缀 `b639bed6`；mac 另跑仓内
`tests/hotkey_cocoa_tap_test.mm`）；构建目录＝mac `build-8r`、Win200
`D:\fns8r`（VS 17 2022 Release，`FENESTRA_BUILD_TESTS=ON` 才有该目标）、
Debian13 `~/fns8r`（Makefiles Release）。证据树
`docs/evidence/fns8-real-20261205/{mac,win200,debian13}/`。

**结论（按 §4 判据逐条，注入档与物理档分开，不合并称「真机全绿」）**：

- WP1 热键：注入/对撞＝Win200 console 会话全绿（命中恰一次＋重叠双进程
  `conflict`/RC=3＋异组合并存＋退出后重注册）；mac＝tap 自注入用例 #80 Passed；
  Debian13＝grab 侧三判据绿、**触发面未证**（见下环境注记 2）。
- WP2 自启：三端写入/回读/清除全绿，外部探针分别＝`reg query HKCU\...\Run` 值出现与
  消失、mac `autostart_enabled()` 跨进程读数、`~/.config/autostart/*.desktop` 逐字内容
  与删除。
- WP3 状态：三端恢复逐字（`x=300 y=260`）、离屏 clamp（Win 640,306／mac
  `clamped:true`／Debian 320,190＝1280×800 居中）、损坏 `state_corrupted
  entry_invalid` 整体回落、maximize 落盘 `"maximized":true`（mac 顺带证物理像素口径）。
- WP4 无边框/透明：三端 `WINDOW_SHOWN open=1 frameless=1 transparent=1` ＋
  `DRAG_REGIONS/MAXIMIZE/UNMAXIMIZE ok`；外部探针＝Win style 位解码（caption 0、
  `WS_EX_LAYERED` 在位）＋截图、mac 圆角半透明实拍、Debian `_MOTIF_WM_HINTS`
  decorations=0 ＋ `Depth: 32` ＋存活（Xvfb 截图全白＝既有判例，降级三料）。
- #26 残差：**多窗焦点回调三端全绿**（`FOCUS index=0/1` 交替，Win console／
  Debian Xvfb／mac）；**二实例定向**＝转发链路真机绿（Secondary RC=0、Primary
  `FORWARDED payload=["deep://demo"]` 逐字保留），目标窗选择在契约层已锚
  （`tests/event_forwarding_test.cpp:217` 起），页面级「只达该窗」的双窗页订阅档
  本轮未跑＝证据缺口，不写成已验。

**环境/测设判例（后续复跑照此避坑）**：

1. **Win ssh 会话（session 0）不能注册全局热键**：`RegisterHotKey` 返回
   gle=1459（`net helpmsg`＝需交互式窗口站）→ 框架如实映射 `Status::Failed`。
   热键真机档**必须**走 `schtasks /SC ONCE /RL HIGHEST` 落 console 会话 1。
2. **Xvfb＋xdotool 的 passive grab 触发不可信**：`xdotool key`/`keydown` 序列下
   F12 的 `KeyPress` 不作为事件送达 grabbing client，且**独立纯 C
   `XGrabKey`＋同注入探针同配置反证亦不触发** ⇒ 归因 Xvfb/XTEST 键路，
   不得据此判 X11 后端红；Linux 触发档需真键盘或真 X 会话（该机 `:0`＝lightdm
   greeter，xauth root 属主，ssh 不可用）。
3. **GTK maximize 是异步的**：调用同拍 `gtk_window_is_maximized` 仍 FALSE（驱动读到
   `max=0`），但退出快照读到 `"maximized":true` 且几何＝WM 扣除 frame 后的
   1280×776 ⇒ 断言要分「即时读数」与「落盘读数」，勿据即时读数报产品红；裸 Xvfb
   无 WM 时最大化几何根本不生效（起 `xfwm4 --replace` 才有桌面档）。
4. **冲突类用例必须重叠跑**：先让主进程退出再启第二进程 ⇒ 必然双 `ok`（假阴）。
   本轮首版即栽在此，改成主进程 `--hold 16000` 期间启对撞进程后 Win 侧翻出
   `conflict`。

**待真人清单**：mac 物理实按热键；Win200（或 H255）重启后自启拉起；H255 双屏拔线
clamp 与跨 DPI 反推；Win/Debian 真实桌面的透明观感与无边框拖拽/贴边手感；mdpad 接线。

## 8. 页面级双窗订阅档收口（2026-12-06 凌晨，dated 追加）

§7 残项「页面级『只达该窗』双窗页订阅档」已三平台×双向全绿收口
（证据＝`docs/evidence/fns8-page-20261206/`）。

- **内核只读观测点**（用户明示批准的碰产品码范围）：`Runtime::active_window_index()`
  纯访问器（零行为变更），`tests/event_forwarding_test.cpp` 三点锚＝初值／
  `focus_window(1)` 写后／关窗墓碑回退＋`activate_on_forward` 接管后归 0。
- **驱动改版**：`examples/system_showcase/` 结构性四分文件（500 行闸门内，同 #14
  判例），`instance-page` 判据链 `CLAIM→FOCUS(active)→PAGESREADY→TRIGGER→FORWARDED→
  PAGE×2→DIRECT/PROBE→RECHECK→VERDICT only_target=1→EXITED`；Secondary 由驱动
  页就绪门后自触发（`--selfexec`），三平台同一命令形态。本轮 harness 哈希见
  证据 README「源码锚」。
- **Win200 首红定性＝测设时序竞速，非产品缺陷**：旧剧本固定 `ping -n 8` 后外触发
  Secondary，Win200 上 W1 页监听器装载晚于转发帧下行——`post_text` 帧到达即丢，
  且 `pending_external_` 契约本就是「实时投递＋应用自取兼容壳、不自动重放」
  （`include/fns/kernel/external_event.h:50-52`）。判别链＝①探针包
  `boot=1,cw=1,sc=[]` 排页脚本与通道对象缺位；②页自 invoke 回环 `probe=not_found`
  证下行通道活；③成熟窗 DIRECT 直投 `probe.direct` 到页证事件腿完好 ⇒ 唯时序可
  解释。页就绪门（轮询 `__boot` 双页齐后才触发）后 A/B 双向逐字绿。

**测设判例（本档新增，后续复跑照此避坑）**：

1. **平台 eval 包装按表达式求值**（`win32_webview_eval.cpp:33` `var v=(SCRIPT)`）：
   多语句脚本在包装内语法错＝`ok=0` 且无 JS 副作用，探针脚本必须单表达式
   （逗号式 `(a.then(...),'inv')`）。
2. **cmd.exe 串首双引号剥引号怪癖**：`std::system("\"exe路径\" 参数…")` 首尾引号被
   剥⇒命令行打散 rc=1 且子进程零输出；无空格路径不加引号即可。
3. **schtasks ghost 自触发再现**：ONCE/ST 任务当晚会自点（前轮 23:58 双跑对撞即此），
   本轮注册即选不可达 ST＋/Run 手触，收证后立刻 Delete 并回读 0 命中。

## 9. 追赶项 F（fenestra#28）· 窗口运行时原语 / 材质效果 / 通用消息框与 http 流式（2026-12-06 设计稿）

> 状态：**草案（未批准）**。体例对齐本档 §1–§5；本节属 #8 域外新增，**不得与 §3.1–§3.4
> 的 WP1–WP4 收口口径混引**，也不得以「已写进本档」充当任何验证层级。母 issue＝
> fenestra#8（保持 OPEN，仅收口窗口系统集成四块）；本档对应新建 **追赶项 F ＝
> fenestra#28**，实施与真机档一律记在 #28 账下。行号锚点已对本会话读到的 main `cb3c567`
> 逐条复核。
> 批准前需裁 §9.9 六个裁决点，写法照 §3.4 裁决点 D。

### 9.1 目标与边界

**目标（三块各一句）**：窗口运行时原语＝把 `Window` 从「生命周期＋几何持久化」补到
「可动、可层级、可开关、可换装」的桌面公共子集；材质效果＝在 #8 WP4 的透明/无边框基座
上叠原生材质（vibrancy / acrylic / mica / blur）且平台判定落表；通用消息框与 http 流式＝
补上「应用作者第一周就会撞上」的两处缺口（message/ask 按钮语义、下载/上传进度与分块读）。

**设计口径一句话**：三块全按 `Platform`/`Window` 可选能力既有体例扩（默认
`NotSupported`/false，真实后端覆写，无头/占位零破坏），回调与命令一律走 #18② 的 Main
marshaling 收口，内置 IPC 命令点分命名且 `name == capability`，探针一律 struct-of-bools
（同 `accessibility_support()` 先例）。

**边界（不做）**：不做 Wayland（Linux 口径＝X11，材质在 Wayland 下直接 `not_supported`）；
不做移动端；不做无边框标题栏前端组件与材质回退 UI（归应用）；不承诺三端像素/观感一致
（判据＝「降级可观察＋不崩＋文档分档」，同 §5 透明窗降级口径）；不改 mdpad／mote 接线
（示教应用另计）；http 不做 WebSocket/SSE 长连接（属独立一档）。

### 9.2 现状盘点（证据，对 main `cb3c567` 复核）

| 事实 | 锚点 |
| ---- | ---- |
| `WindowOptions` 仅 `title/width/height/resizable/frameless/transparent`；`Window` 面＝show/hide/close/title/get_state·apply_state/focus/parent·modal/drag_regions·start_drag/maximize·unmaximize——**无 minimize、无全屏、无层级、无运行时几何、无装饰/阴影/鼠标穿透开关、无主题** | `include/fns/kernel/window.h:16-27`、`:36-143` |
| 全仓检索 `fullscreen` / `always_on_top` / `set_position` / `badge` / `ignore_cursor` / `vibrancy` / `acrylic` / `mica` / `set_effects` 在 `include`＋`src`＋`tools`＋`updater` 均**零命中**；`minimize` 三处命中全是 autostart 注释里的 `--minimized` 字面串（非 API） | 本会话 grep（main `cb3c567`） |
| 主题只有**只读探测**：`SystemSnapshot::dark_theme`（轮询收敛），无反向设置入口 | `include/fns/kernel/system.h:17-21` |
| 对话框只有文件框＋模态确认/三选一：`confirm_dialog`／`confirm_save_dialog` 三后端已实现（Win 优先 `TaskDialogIndirect`，回退 `MessageBox` 时按钮文案不可定制），**无 message/ask 自定义按钮语义** | `include/fns/kernel/platform.h:125-142`；`include/fns/kernel/dialog.h:16`（`FileDialogOptions`）；`src/platform/windows/win32_platform.cpp:204`；`src/kernel/runtime_window.cpp:227/:404`；回退档口径已记 `docs/api.md:165` |
| `http.fetch` 为**一次性响应体**：`max_response_bytes` 上限截断置 `truncated`，无分块读句柄、无进度事件；传输层三后端已统一（重定向环由命令层驱动） | `src/kernel/http_commands.cpp:181/:232/:293/:305-318`；`docs/capability-matrix.md §3.17` |
| 内置窗口命令装配点＝`register_window_state_commands()`／`register_frameless_commands()` 在 `runtime_commands.cpp:22-23`，http 在 `:27`；命令面写法（`name==capability`、`exec_on=Main`、`{"index":N}` 省略取调用窗、失败三要素 detail）以 `runtime_frameless.cpp:68-118` 为范本 | `src/kernel/runtime_commands.cpp:22-27`；`src/kernel/runtime_frameless.cpp:68`；`src/kernel/runtime_window.cpp:59/:77/:106` |
| **声明式面止于四键**（非漂移）：`[window]` 只解析 `title/width/height/resizable`，WP3/WP4 的 `frameless`/`transparent` 与 `window_state_file`/`restore_on_start` 从未进 TOML——现有文档一律以 C++ 口径记载（`docs/api.md:184`/`:576`、`docs/getting-started.md:309` 的 `cpp-frameless-config.txt` 片段），**没有任何文档承诺过这些 TOML 键**。本稿补键＝净新增声明式面，落地时须同步 api.md 记载口径，勿按「修 bug」记账 | `src/kernel/config.cpp:142-157`；`src/kernel/config_binding.cpp:26` |
| 事件面已有 `window.self_info`／`close_requested`／`closed`／`state_*`，**无 resized/moved/focus/scale-factor 类几何事件**；定向投递入口 `deliver_topic_to_window` 已公开 | `src/kernel/runtime_window.cpp:265/:286`；`src/kernel/runtime_window_state.cpp:133-245`；§6 Phase B 补记（`deliver_topic_to_window` 提为公开） |
| 500 行闸门已逼出四分文件纪律（本档 WP 各自独立 TU＋独立契约测试），本稿继续沿用 | `README.md` 「工程约束」；`scripts/check_line_limit.py` |

### 9.3 共通体例

```cpp
// include/fns/kernel/window_attrs.h（新头：纯数据＋纯函数段，守 500 行闸）
enum class WindowTheme { System, Light, Dark };
enum class WindowVisibility { Visible, Hidden, Minimized, Maximized, Fullscreen };
```

```cpp
// include/fns/kernel/platform.h —— 追加式，默认全 false（同 AccessibilitySupport 形态）
struct WindowFeatureSupport {
    bool runtime_geometry = false;      // set_size / set_position / set_bounds
    bool size_limits = false;           // set_min_size / set_max_size
    bool center = false;
    bool minimize = false;
    bool fullscreen = false;
    bool always_on_top = false;
    bool always_on_bottom = false;
    bool visible_on_all_workspaces = false;
    bool skip_taskbar = false;
    bool toggle_decorations = false;
    bool shadow = false;
    bool toggle_resizable = false;
    bool maximizable = false;
    bool minimizable = false;
    bool closable = false;
    bool focusable = false;
    bool enabled = false;
    bool ignore_cursor_events = false;
    bool theme = false;
    bool icon = false;
    bool badge_count = false;
    bool taskbar_progress = false;
    bool scale_factor_read = false;
    bool geometry_events = false;       // resized / moved / scale_factor_changed
};
virtual WindowFeatureSupport window_feature_support() const { return {}; }
```

几何口径全篇唯一：沿用 `WindowState`（`width/height`＝客户区物理像素、`x/y`＝外框左上角、
主屏原点锚定），`Rect` 复用 `window_frameless.h:18-26`；跨 DPI 换算按目标屏反推外框
（`apply_state` 既有入口），不引入第二套坐标系。

### 9.4 第一档 · 窗口运行时原语

```cpp
// include/fns/kernel/window_attrs.h —— 布尔开关一次性 patch（未出现字段不动）
struct WindowFlags {
    std::optional<bool> decorations;
    std::optional<bool> shadow;
    std::optional<bool> resizable;
    std::optional<bool> maximizable;
    std::optional<bool> minimizable;
    std::optional<bool> closable;
    std::optional<bool> focusable;
    std::optional<bool> enabled;
    std::optional<bool> always_on_top;
    std::optional<bool> always_on_bottom;
    std::optional<bool> skip_taskbar;
    std::optional<bool> visible_on_all_workspaces;
    std::optional<bool> ignore_cursor_events;
};
// 纯函数段：严格解析＋超限/非法整体拒绝不半应用（同 parse_drag_regions 纪律）
bool parse_window_flags(std::string_view payload, WindowFlags& out);
std::string serialize_window_flags(const WindowFlags& in);   // 只输出已设项
```

```cpp
// include/fns/kernel/window.h（:143 之前追加，默认后端全 NotSupported，三实后端覆写）
// ---- 几何 ----
virtual Result<Rect> bounds() const { return Status::NotSupported; }
virtual Status set_size(Extent client_size) { return Status::NotSupported; }
virtual Status set_position(int frame_x, int frame_y) { return Status::NotSupported; }
virtual Status set_bounds(const Rect& frame) { return Status::NotSupported; }  // 一次 Move+Resize，无中间态
virtual Status center() { return Status::NotSupported; }                       // 主屏 work area 居中
virtual Status set_min_size(Extent size) { return Status::NotSupported; }
virtual Status set_max_size(Extent size) { return Status::NotSupported; }
virtual Status size_limits(Extent& min_out, Extent& max_out) const { return Status::NotSupported; }
// ---- 状态动作 ----
virtual Status minimize() { return Status::NotSupported; }
virtual Status restore() { return Status::NotSupported; }            // 最小化/最大化/全屏 → 普通态
virtual Status set_fullscreen(bool enable) { return Status::NotSupported; }
virtual Status set_maximized(bool maximized) { return Status::NotSupported; }
// ---- 层级 / 可见性 ----
virtual Status set_always_on_top(bool enable) { return Status::NotSupported; }
virtual Status set_always_on_bottom(bool enable) { return Status::NotSupported; }
virtual Status set_visible_on_all_workspaces(bool enable) { return Status::NotSupported; }
virtual Status set_skip_taskbar(bool enable) { return Status::NotSupported; }
// ---- 开关 ----
virtual Status apply_flags(const WindowFlags& flags) { return Status::NotSupported; }
// ---- 外观 / 图标 ----
virtual Status set_theme(WindowTheme theme) { return Status::NotSupported; }
virtual Status set_icon_png(std::string_view png_bytes) { return Status::NotSupported; }
virtual Status set_badge_count(std::optional<int> count) { return Status::NotSupported; }
virtual Status set_taskbar_progress(double ratio) { return Status::NotSupported; }  // 0.0..1.0
// ---- 只读探针 ----
virtual bool is_fullscreen() const { return false; }
virtual bool is_minimized() const { return false; }
virtual bool is_maximized() const { return false; }
virtual bool is_focused() const { return false; }
virtual bool is_visible() const { return is_open(); }
virtual Result<double> scale_factor() const { return Status::NotSupported; }
```

事件（新 topic，UI 线程发布＋`deliver_topic_to_window` 定向，广播仍恰一次）：

```
window.resized              {"index":0,"width":1280,"height":800}
window.moved                {"index":0,"x":300,"y":260}
window.focused / window.blurred   {"index":0}
window.visibility_changed   {"index":0,"visible":true,"minimized":false,"maximized":false,"fullscreen":false}
window.scale_factor_changed {"index":0,"scale":1.5}
```

命令面（点分、`name==capability`、`exec_on=Main`、payload 省略 `index` 取调用窗）：

| 命令 | payload | result | 标记 |
| ---- | ---- | ---- | ---- |
| `window.get_info` | `{"index"?}` | 几何＋全部 flag＋scale＋visibility 快照 | `sync_ok=true`（内存级读） |
| `window.set_size` / `set_position` / `set_bounds` / `set_min_size` / `set_max_size` | 数值对象 | `{"applied":true,"bounds":{...}}` | Main |
| `window.center` | `{"index"?}` | `{"bounds":{...}}` | Main |
| `window.minimize` / `restore` / `set_maximized` / `set_fullscreen` | `{"index"?,"enable"?}` | `{"status":"ok"}` | Main |
| `window.set_flags` | patch 对象 | `{"applied":[...],"skipped":[{"flag":"shadow","reason":"not_supported"}]}` | Main |
| `window.set_theme` / `set_icon_png` / `set_badge_count` | `"theme":"dark"` / `png_base64` / `count`（null＝清） | `true` | Main |

不支持的后端一律回 `not_supported`，`skipped` 逐项带原因——**不得静默当成功**。

`[window]` 新键（补 §9.2 声明式缺席账，一并把 WP3/WP4 欠的键接上）：
`frameless` `transparent` `always_on_top` `fullscreen` `decorations` `shadow`
`minimizable` `maximizable` `closable` `focusable` `skip_taskbar` `center` `theme`
`min_width` `min_height` `max_width` `max_height` ＋ `[window.state] file` /
`restore_on_start`。未知键继续走 `UnknownKey`＋行号。

文件切分（每文件 ≤500 行）：`window_attrs.{h,cpp}`（纯函数段）＋
`runtime_window_geom.cpp` ＋ `runtime_window_attrs.cpp` ＋
`win32_window_attrs.cpp` / `cocoa_window_attrs.mm` / `x11_window_attrs_gtk.cpp` ＋
`tests/window_attrs_test.cpp`（Fake 记录序）＋ `tests/window_flags_test.cpp`（parse 边界）。
X11 TU 在 mac 不编译＝推前照例走 Debian13 `-fsyntax-only` 序检（含头包含顺序与
`::Window` 遮蔽判例）。

### 9.5 第二档 · `set_effects` 材质效果

```cpp
// include/fns/kernel/window_effects.h（新头）
enum class WindowMaterial {
    None,
    WindowBackground, HudWindow, FullScreenUI, Menu, Popover, Sheet,
    Selection, Titlebar, Tooltip, ContentBackground, UnderWindowBackground,
    UnderPageBackground, Sidebar,          // macOS NSVisualEffectMaterial 直译
                                           // （NSVisualEffectMaterialWindowState 已废弃，不收录；
                                           //  且裸名会与 window_state.h:18 的 WindowState 撞名）
    Mica, Acrylic, Tabbed,                 // Windows 11
    Blur,                                  // Linux 合成器
};
enum class WindowEffectState { Active, Inactive, FollowsWindowActiveState };

struct WindowEffectOptions {
    std::vector<WindowMaterial> fallback_chain;   // 按序取第一个本端可用（公共子集形态）
    WindowEffectState state = WindowEffectState::Active;
    std::optional<std::string> tint_rgba;         // "#RRGGBBAA"，仅 Win/GTK 生效
    std::optional<int> corner_radius;             // Win11 DWMWA_WINDOW_CORNER_PREFERENCE
};
// 纯函数段：链上限、未知字面量、色值/半径边界，非法整体拒绝
bool parse_window_effects(std::string_view payload, WindowEffectOptions& out,
                          std::string& reason);
std::vector<WindowMaterial> platform_materials();  // 编译期可用集（≠运行时可用）
```

```cpp
// Window 追加（基座＝本档 §3.4 WP4 的 frameless/transparent）
virtual Status apply_effects(const WindowEffectOptions& options) { return Status::NotSupported; }
virtual Status clear_effects() { return Status::NotSupported; }
// Platform 追加
virtual bool window_effects_supported() const { return false; }
virtual std::vector<WindowMaterial> window_available_materials() const { return {}; }
```

命令 `window.set_effects` / `window.clear_effects`（Main，capability 同名）；
`[window] effects = ["mica","acrylic"]` ＋ `effect_state` / `effect_tint` / `effect_radius`
（复用标量＋列表语法，零新增解析面）。

**运行时判定必须落表**（不接受「编译期可用＝运行时可用」）：

| 端 | 判定 | 失败档 |
| ---- | ---- | ---- |
| Win | build 22000→mica、22621→tabbed、19041→acrylic；`DwmExtendFrameIntoClientArea` 可用＋DWM 合成在位（复用 WP4 的 DWM 探针）；RDP/合成关闭 | Win10 与 Win200 一律 `not_supported`——**拿 Win200 跑必然红，作反向锚** |
| mac | `NSVisualEffectView` 无版本门槛，但须与 WP4 的透明标题栏形态叠加（`opaque=NO`＋`backgroundColor=clear`），圆角外透出观感 | 无（观感档需物理桌面实拍） |
| X11/GTK | 仅在检测到合成器时写 KWin `_KDE_NET_WM_BLUR_BEHIND_WINDOW` atom；无合成器／Wayland 会话 | `not_supported`。Xvfb 恒无合成器＝只记「atom 写入」档，截图恒白判例已知，观感留真桌面 |

### 9.6 第三档 · 通用消息框 ＋ http 流式

```cpp
// include/fns/kernel/dialog.h 追加
enum class MessageKind { Info, Warning, Error, Question };

struct MessageDialogOptions {
    std::string title;
    std::string message;
    MessageKind kind = MessageKind::Info;
    std::string primary_label;                  // 空＝系统本地化「确定」
    std::vector<std::string> extra_buttons;     // 上限 3（同 kMaxDragRegions 纪律）
    bool cancelable = true;                     // false＝无取消按钮；Esc 行为归后端，不承诺
};
struct MessageDialogResult {
    bool confirmed = false;
    std::optional<std::size_t> button_index;    // 0＝primary，1..＝extra_buttons；取消 nullopt
};
using MessageDialogCallback = std::function<void(const MessageDialogResult&)>;
bool valid_message_dialog_options(const MessageDialogOptions&) noexcept;  // 纯校验，零系统调用
```

```cpp
// Platform 追加（默认 false＝无按钮语义的后端不被 message 命令误用）
virtual bool message_dialog(Window& window, const MessageDialogOptions& options,
                            MessageDialogCallback callback) { return false; }
// Runtime 追加（与 request_file_dialog 同形态，错误带三要素 detail）
std::expected<void, CommandError> request_message(const MessageDialogOptions&,
                                                  MessageDialogCallback, std::size_t index = 0);
std::expected<MessageDialogResult, CommandError>
    request_message_sync(const MessageDialogOptions&, std::size_t index = 0);  // 供 quit_guard 栈内复用
```

命令 `window.message` / `window.ask`：`exec_on=Main` ＋ `interactive=true`（豁免超时、
Cancel 仍生效，同对话框等待用户应答的先例），capability 同名。回调在 UI 线程恰一次；
Worker 线程调用回 `wrong_thread`＋日志行（复用 `dialog.wrong_thread` 口径）。回退档如实：
Windows `TaskDialogIndirect` 不可用时 `MessageBox` 按钮文案不可定制，该差异要进
`skipped`/日志而非假装生效——同 `docs/api.md:165` 已记的本地化判例。

```cpp
// include/fns/kernel/http_commands.h 追加（三 WP，工程量差一个数量级，顺位见 §9.7）
struct HttpCommandOptions {
    // 既有字段...
    bool emit_progress = false;          // WP-A：默认 false＝响应语义与今日逐字节一致
    int progress_min_interval_ms = 100;  // 事件节流下限
};
// WP-A 事件 http.progress：
//   {"url","phase":"header"|"body"|"done","consumed":N,"total":N|null,"truncated":bool}
// WP-B 分块句柄（进程内注册表＝同 shell kill 注册表模式，槽位销毁必摘）
//   http.open  {"method","url","headers","body"?} → {"handle":"h1","status":200,"headers":{...},"total":N|null}
//   http.read  {"handle":"h1","max_bytes":65536}   → {"data_base64":"...","eof":false,"consumed":N}
//   http.close {"handle":"h1"}                     → {"closed":true}   // 幂等，未命中不报错
std::expected<std::string, CommandError> http_open(const HttpCommandOptions&, std::string_view payload,
                                                   std::string& handle_out);
std::expected<std::string, CommandError> http_read(std::string_view handle, std::size_t max_bytes,
                                                   std::size_t& consumed_out);
void http_close(std::string_view handle);
// WP-C 上传（文件段路径必须先过 FsOptions::roots / FsTemporaryScope）
//   http.upload {"path","url","field","headers"?} → {"status":200,"sent":N}
//   事件 http.upload_progress {"path","consumed","total","phase"}
```

三端底座统一走**分块读循环**（curl `XFERINFOFUNCTION`／NSURLSession `didReceiveData`＋
`didWriteData`／WinHTTP `InternetReadFile` 循环），不依赖平台原生进度回调——winhttp 侧
没有等价进度钩子，按循环计数才能三端同口径。

### 9.7 阶段拆解与验收判据

**建议顺位 WP-F1→F6**：F1 几何与状态动作（纯增量、三端都有直接原生对应物）；
F2 布尔开关组＋探针＋`[window]` 声明式补键（含 WP3/WP4 欠的键）；F3 几何事件；
F4 材质（独立一档，含 Win 版本闸表）；F5 消息框；F6 http WP-A→B→C 可单独停。

- **F1**：`bounds/set_size/set_position/set_bounds/center/minimize/restore/set_fullscreen/
  set_maximized` ＋对应命令。契约测试 `tests/window_attrs_test.cpp`（Fake 记录序＋默认值
  逐字节回归锚＝不调用新 API 时行为与今日一致）。**变异必红**＝把 `window_feature_support()`
  某位硬编码 true 则「探针与实际覆写一致」断言翻红（先例 `tests/autostart_test.cpp` 真状态
  回读锚）。真机档＝Win200 全屏/还原样式往返＋H255 双 DPI 位置往返（awareness 混读禁令照
  troubleshooting）；mac 物理桌面 miniaturize/`toggleFullScreen:` 观感；Debian13 xfwm4
  下 `iconify`/`fullscreen` 往返＋`xwininfo` 几何对拍。
- **F2**：`apply_flags` ＋ `window.get_info` ＋ `[window]` 新键。契约测试表驱动 patch 语义
  （未出现字段不动、非法整体拒绝、`skipped` 逐项原因）。真机档＝Win `GetWindowLongW`
  位回读（复用 WP4 的 P/Invoke 探针手法）、mac `styleMask`/`collectionBehavior` 回读、
  GTK `gtk_window_get_decorated`/`_NET_WM_STATE_SKIP_TASKBAR` 经 `xprop` 回读。
  **`skip_taskbar`/`badge_count`/`taskbar_progress` 的 mac/GTK 大面积 `not_supported`
  按裁决点 F-D 定档。**
- **F3**：几何事件。判据含**回环自证**：自触发一次 `set_position` 后 `window.moved`
  条数落在报告里（X11 `configure-event` 回声不静默去重），手法照 §8 页面级双窗档的
  「自击回执＋回环探针」。
- **F4**：材质。契约测试＝parse 链上限/未知字面量/色值边界＋「链全不可用→not_supported
  且不半应用」。真机档＝Win11（H255）三材质实拍＋build 判定表逐档对撞、Win200 必然
  `not_supported`（反向锚）；mac 圆角外透出实拍（`WP4` 的 `mac/frameless-transparent.png`
  同型）；Debian13 只记 atom 写入档。
- **F5**：消息框。契约测试＝`valid_message_dialog_options` 表驱动（控制字符、按钮数上限、
  空 primary）＋Worker 线程回 `wrong_thread`。真机档＝Win200 双路（`TaskDialogIndirect`
  在位/摘除后 `MessageBox` 回退，按钮文案差异如实落档）；mac `NSAlert` 恰一次回调；
  Debian13 GTK 模态。
- **F6**：WP-A 只加进度事件（响应体形状逐字节不变为回归锚）；WP-B 句柄注册表生命周期
  挂 WebView 槽位销毁＋`Runtime` 析构清理，**收账判据用现成 `leak_probe cmds` 稳态回归
  （k≈0 handle/轮）**，不做纯功能档；WP-C 上传路径必须先过 fs 守卫，越界回 `forbidden`。

每 WP 的 showcase＝`examples/` 示教应用接线＋真机证据入 `docs/evidence/fns-F*-<date>/`；
文档回写＝`docs/api.md` §4/§5、`docs/capability-matrix.md` 总览矩阵新增行＋§3 新条目
（按该档 §1 状态口径，落地前不回填）、`docs/getting-started.md` 锚。

### 9.8 风险

- **几何口径三端不一**：Win32 物理像素、mac/GTK 逻辑点（`docs/api.md:211` 尺寸语义），
  `set_position` 的 x/y 到底是客户区左上还是外框左上，三端原生 API 给的不是同一件事——
  契约必须在 §9.3 一句话钉死（外框左上、主屏原点锚定），且真机档逐字对拍，否则跨 DPI
  恢复与 #18③ 的 `560x680` 客户区恒定判例互相打脸。
- **Win32 全屏无原生 API**：需自存 restore 矩形＋样式改写，与 §3.4 的 `WS_THICKFRAME`
  裁剪逻辑必然耦合（裁决点 F-B）。
- **`set_theme` 只管原生装饰**：Win `DWMWA_USE_IMMERSIVE_DARK_MODE`（属性号 19/20 随
  SDK 版本漂移）、mac `appearance`、GTK 靠 CSS 名——**页面主题仍归应用 CSS**，文档不得
  写成全链路深色（同 `csp.violated` 那种「留空不伪造」纪律）。
- **材质是观感承诺，不是功能承诺**：同一无障碍/主题设置、不同显卡与远程桌面下结果不同，
  判据只到「样式到位＋不崩＋可实拍」。
- **探针与实际覆写漂移**：`WindowFeatureSupport` 一旦有位没被后端如实覆写，命令面就会
  假装可用。F1 的变异锚把这条钉成硬断言（每位都要有对应覆写或明确 `NotSupported` 用例）。
- **http 分块句柄是新增资源生命周期**：泄漏面比 fetch 大得多，必须绑 `e2e_cmd_plane_leak`
  类稳态回归；句柄跨 WebView 重建/窗口关闭的失效语义要明确（建议随槽位墓碑一并摘除）。
- **`set_maximized(bool)` 收编 `maximize()/unmaximize()` 属破坏性改动**（裁决点 F-E）：
  已发布 API 与 mdpad/mote 现有调用点要先盘点，宁可乐观共存也不裸替换。

### 9.9 裁决点（待用户裁定）

- **F-A 布尔开关的命令面形态**：①一条 `window.set_flags`（patch 语义，注册面小、绑定体积
  小，但失去逐开关授权粒度）；②每个开关同名单命令（`window.set_always_on_top` 等，
  授权粒度对齐 `fs.read`/`fs.write` 分立先例）。**倾向②**（历史口径一致），代价＝十几个
  近乎相同的 descriptor。
- **F-B Win32 全屏自存 restore 矩形归谁**：①框架内建（与 WP4 样式逻辑合并，应用只调
  `set_fullscreen`）；②留给应用自存。倾向①。
- **F-C 主题事件**：`set_theme` 之外是否并入现有 ~1s 系统偏好轮询、额外发
  `window.theme_changed`（现在只有 `SystemSnapshot` 只读＋`accessibility.changed` 先例）。
- **F-D 三端大面积不可用的项（`skip_taskbar`/`badge_count`/`taskbar_progress`）是否收录
  第一档**：①收录＋探针如实 false；②整组推后。倾向①（成本只在探针，收益是 mac dock
  badge 这类真实需求）。
- **F-E `Window::set_maximized(bool)` 是否收编既有 `maximize()/unmaximize()`**：收编更干净，
  但那是本档 WP4 已发布并双推过 API。倾向**乐观共存、旧 API 不动**，新 API 只作幂等总闸。
- **F-F http 做到哪一档**：只做 WP-A 进度事件（小、语义不变），还是直达 WP-B 分块句柄
  （新增资源生命周期）。**倾向先 A**，B/C 视真实应用需求再开。

> **2026-12-06 勘误（翻根）**：本稿写作时根 `README.md` 即中文全册手册；现根 `README.md` 为英文落地页（提交 `5a1cca3`），
> 手册在 `README.zh-cn.md`。本稿内不带行号的 `README` 引用按此理解；带行号的锚按两段位移换算（684 行逐行实测）：原行号 ≤ 396 → 现文 = 原 − 10（手册头部英文摘要块删除所致）；原行号 ≥ 397 → 现文 = 原 − 8（#10 WP-F 在「发布与代码签名」章追加 2 行）。
> 旧第 17 行起逐行对齐，684 行仅 3 处不符＝被改写的「文档」英文入口行、旧 447 行（#10 WP-F 重写）与旧 695 行（许可笔 Apache-2.0→MIT）。个别锚在翻根前已随手册正文增长而漂移，引用前回 `README.zh-cn.md` 现文核对。
> 历史段落不改写，仅本条追加。

> **dated 锚点校正（2026-12-08 00:05 · 主线）**：`:4` 注记里的 `updater/include/fns/updater/updater.h@654efc2:87`（`Updater::check_now()`）现应读作 `updater-back/include/fns/updater_back/updater.h:87`＝纯搬家、行号同值；同行 `mdpad/generated/command_registry.gen.cpp:216-225` 与 `src/commands.cpp:190` 属 **mdpad** 侧文件（本仓同名生成件仅 56 行；现测 mdpad 那件 259 行、其 `src/commands.cpp:190`＝`UpdateInfo update_check()`），非缺陷。详见 `docs/updater-electron-comparison.md` §12 末段 dated 块。
