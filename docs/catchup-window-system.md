# 高频窗口与系统集成能力设计（fenestra#8 追赶项 A）

> 状态：**已采纳（2026-12-05 午后，交付轮批量词「把没完工的按优先顺序全做了」；四裁决点按本稿建议案落定＝A② post 收口／B① 安装器卸载段＋回读真状态／C② 框架读写＋应用给路径（较会话早期呈报的「序列化钩子」方案翻案——装配期 restore 早于前端就绪、应用侧 IPC 拿不到该时序，钩子不可行）／D② 显式 drag_regions API）**。原「草案（未批准）」状态行保留作历史口径。行号锚点已对本会话读到的 main `488fc28` 源码逐条复核；未核实项标「待核」。体例对齐 `docs/window-lifetime-quit.md` / `docs/fs-write-guard.md` / `docs/about-window-win-dual-dpi.md`。
> issue 复核注记（silent updater 检测侧）：按名检索 `wake_for_updates` / `update_now` / `fns:check-updates` 在 fenestra 与 mdpad 两仓工作树均未命中；注记所指 `5ec8df8` 实为 **mdpad** 的 docs 笔（残差⑥/⑦台账回填，正文含「可注入状态回归半边已归 fenestra#8」），两仓实际检测侧落面＝mdpad 应用层 `update_check` 命令（mdpad `src/commands.cpp:190`）＋fenestra `Updater::check_now()`（`updater/include/fns/updater/updater.h:87`）。检测侧不属本稿范围，仅如实引用；注记与仓内检索的出入留关账对账（待核）。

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
| 内置 IPC 命令面＝点分（`fs.read/write/write_atomic/stat/list`、`window.self_info/close/set_dirty`、`app.quit`、`about.*`，后四者 exec_on=Main）；**无 `window.open`**（多窗由应用层注册，mdpad cmdgen 线名 snake_case、capability 点分）；事件主题＝点分串经 `deliver_topic` 回传前端 | `fs_commands.cpp:176-192`；`runtime_window.cpp:59-108`；`runtime_about.cpp:42/:58`；mdpad `generated/command_registry.gen.cpp:216-225`、`src/main.cpp:159`；`event.h:17-31`、`docs/api.md:545` |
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
