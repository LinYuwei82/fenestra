# 故障排查

<a id="windows-file-drop-noop"></a>
## Windows 文件拖放：拖进来毫无反应

**关键词**：Windows 文件拖放 / 拖放无反应 / 红色禁止光标 / 禁止符号 / `DragEnter` 后立刻 `DragLeave` / 收不到 `Drop` / `DROPEFFECT_NONE` / WebView2 `IDropTarget` / `AllowExternalDrop`

### 症状

- Windows 上启用 `Runtime::set_file_drop_handler` 后，文件拖入窗口不触发任何回调，页面也收不到 `file_drop` 消息。
- 指针进入正文区时显示红色禁止光标（禁止符号）。
- 拖放目标先收到 `DragEnter`，紧接着收到 `DragLeave`，始终收不到 `Drop`。
- 用户侧描述通常只有一句：「把文件拖进来毫无反应」。

### 日志特征

在 `IDropTarget` 实现里打点后，典型序列为：

```text
DragEnter(QueryGetData=S_OK, effect=COPY) → DragLeave → 无 Drop
```

`QueryGetData` 返回 `S_OK` 说明数据本身是合法的 `CF_HDROP`，问题不在路径格式，而在**拖放事件被另一个目标接走**。

### 影响范围

- 仅 Windows（WebView2）路径；macOS 的 WKWebView 与 Linux 的 WebKitGTK 不走这套渲染子窗口逻辑。
- **mdpad 和 mote 两个狗粮应用都撞过同一个问题**，症状都是「拖进来毫无反应」。

### 根因

`ICoreWebView2Controller4::AllowExternalDrop(FALSE)` 只能阻止 Chromium **新建**拖放目标，拦不住它已经注册在渲染子窗口上的目标。

如果只在控制器父窗口注册自己的 `IDropTarget`：

1. 指针进入正文区后，实际落在 `Chrome_RenderWidgetHostHWND`（或其上级 Widget 窗口）；
2. 该窗口上 Chromium 已注册的拖放目标先接管；
3. 它不接受文件拖放时返回 `DROPEFFECT_NONE`；
4. 宿主看到的就是 `DragEnter` → `DragLeave`、红色禁止光标、永远等不到 `Drop`。

### 修法

框架的最终实现见 `src/platform/windows/win32_webview_drop.cpp`：

1. 先把 `AllowExternalDrop` 设为 `FALSE`；
2. 按「离指针最近」优先注册窗口：`Chrome_RenderWidgetHostHWND` → `Chrome_WidgetWin_1` → `Chrome_WidgetWin_0` → 控制器父窗口；
3. 子窗口返回 `DRAGDROP_E_ALREADYREGISTERED` 时，先 `RevokeDragDrop` 撤销 Chromium 已注册的目标，再注册自己的；
4. 某个窗口注册失败（例如跨进程窗口）就继续向上一层回退，第一个成功即停止；
5. 只接受 `CF_HDROP`，`Drop` 时用 `DragQueryFileW` 取出真实路径；
6. `set_file_drop_handler({})`、析构与 WebView 销毁路径撤销**实际注册成功的那个窗口**，不会留下悬空 target。

修复后：`DragEnter` / `DragOver` 返回 `DROPEFFECT_COPY`，`Drop` 触发 C++ 回调并拿到真实绝对路径。

### 验证

- 拖入单个或多个文件，`FileDropCallback` 收到对应路径列表；
- 页面收到 `{"type":"file_drop","paths":[...]}`；
- 拖入纯文本或图片时无回调（只接受文件），光标不再是禁止态。

### 预防

- 使用 `Runtime::set_file_drop_handler` 即可，不需要也不应该自己再向父窗口注册 `IDropTarget`。
- 启用后不要调用 `set_file_drop_enabled(true)`，否则 `AllowExternalDrop` 被改回 `TRUE`，WebView2 会重新抢走拖放。
- 接受「页面内 HTML5 拖放（文本/图片拖入、`dragover` 高亮）不可用」的代价；需要页面内拖放时不要启用原生文件拖放接管。

相关：[上手教程 · Windows 文件拖放](getting-started.md#windows-file-drop) · [API 参考 · Windows 拖放接管细节](api.md)

<a id="windows-chinese-path"></a>
## Windows 中文路径打不开或乱码

**关键词**：Windows 中文路径 / 中文文件名乱码 / 打开失败 / 目录定位落空 / 另存为预填乱码 / ACP / GBK / `path::string()` / `fs::path(std::string)` / `native()` / `utf8_to_utf16`

### 症状

- 中文文件名打开失败，或读到/写出的文件名显示为乱码。
- 中文目录定位落空：期望落在 `D:\资料\项目`，实际找不到或落到别的目录。
- 另存为对话框预填中文文件名时乱码，或者预填为空。
- 同一份代码在 macOS / Linux 正常，只在 Windows 出现。

### 错误与日志特征

`fs::path(std::string)` 在 Windows 按 ACP（简中系统通常是 GBK）解码 UTF-8 字节，可能直接抛出：

```text
No mapping for the Unicode character exists in the target multi-byte code page
```

执行器捕获后会向前端回一个没有上下文的 `failed`；如果路径碰巧能被 ACP 解码，则不会报错，而是**静默落到另一个文件名/目录**，更难排查。

### 影响范围

- Windows（MSVC + WebView2）路径；macOS / Linux 的 `path::string()` 本身就是 UTF-8，通常不暴露问题。
- 覆盖位置：内置 `fs_commands`（`fs.read` / `fs.write` / `fs.list`）、`win32_dialog.cpp` 的文件名与父目录预填、`dialog.cpp` 的选项校验。
- 后续判例（2026-12-05，#9 WP4）：`fns build` 的 `[package] resources` 打包同样踩入站方向——TOML UTF-8 窄串直接承接 `fs::path`，非 ASCII dest 目录段按 ACP 解码双重编码落盘（`中文`→`涓枃`，Win200 真机实证），`package_resources.cpp` 已按本守则改为先 `MultiByteToWideChar(CP_UTF8)` 再进 path；`cli_package_resources` 增加非 ASCII dest 回归用例。

### 根因

`std::filesystem::path::string()` 在 Windows 返回的是 **ACP 窄串**，而框架对命令行、JSON、IPC 的路径约定是 **UTF-8**。两边直接对接就会错位：

- 出站：`path::string()` 得到 GBK 字节 → 被当作 UTF-8 交给 `utf8_to_utf16` → 中文变乱码；
- 入站：`fs::path(std::string)` 把 UTF-8 字节按 ACP 解码 → 指向另一个路径，或直接抛异常。

`dialog.cpp` 里还有一处更隐蔽的隐患：`path::string()` 在 `noexcept` 函数中遇到无法表示的字符会抛异常，直接 `std::terminate`，表现为进程无提示退出。

### 修法

全程使用原生宽字符，只在文本边界做显式转换：

1. Windows 内部持有 `std::wstring` / `path::native()`；
2. 进入 `fs::path` 前，用 `MultiByteToWideChar(CP_UTF8, ...)` 把 UTF-8 转宽字符；
3. 离开 `fs::path` 后，用 `WideCharToMultiByte(CP_UTF8, ...)` 转回 UTF-8，再写 JSON / IPC / 日志；
4. 不要用 `filename().string()`、`parent_path().string()` 做「窄串往返」；
5. `noexcept` 校验函数按原生字符检查控制字符，不要在里面调用 `path::string()`。

`win32_dialog.cpp` 的预填因此改为：

```cpp
dialog->SetFileName(options.default_path.filename().native().c_str());
SHCreateItemFromParsingName(options.default_path.parent_path().native().c_str(), ...);
```

### 反直觉点：测试自己也会踩

`fs_commands_test.cpp` 曾用 `fs::path(std::string)` 构造期望路径。测试代码把 UTF-8 字节按 ACP 解码后，**读到了另一个文件**，断言失败。CI 报出来的现象看起来像「实现有 bug」，实际是测试侧构造错误。测试与实现必须用同一套 UTF-8 ↔ 原生宽字符转换，否则中文用例会互相误导。

### 验证

- 用中文文件名与中文目录跑 `fs.write` → `fs.read` → `fs.list`，路径与内容都正确；
- 另存为对话框能正确预填中文文件名，且默认目录定位到中文父目录；
- Windows 事件日志/控制台无 `No mapping for the Unicode character...`，进程不因校验函数退出。

### 预防

- 路径在 JSON / IPC / 日志边界统一约定为 UTF-8，进入平台层立即转原生宽字符。
- 禁止 `path::string()` 与 `utf8_to_utf16` 直接串联，也禁止 `fs::path(std::string)` 直接承接前端传入的 UTF-8。
- 中文路径用例必须覆盖 Windows CI，并同时校验「构造的期望路径」与「命令返回的路径」。

相关：[上手教程 · Windows 中文路径](getting-started.md#windows-chinese-path) · [API 参考 · 文件系统命令集](api.md)

## fs.write / fs.write_atomic 返回 conflict：文件可能被外部修改

### 症状

带守卫字段的写请求（`if_exists` / `expect_mtime` / `expect_size`，见 [API 参考 · 文件系统命令集](api.md)）返回 `Error`，`code === "conflict"`，detail 形如「fs.write 被写守卫拒绝：基线校验失败，期望 mtime=…，路径 … 实际 size=…，mtime=…」。文件内容与请求前一致——**守卫拒绝意味着什么都没写**，这不是写入失败损坏，而是保护生效。

### 根因

乐观并发基线过期：应用经 `fs.read` 拿到的 `mtime` / `size` 与当前磁盘状态不一致，典型场景是用户在外部编辑器改过同一文件、应用又点了保存。也可能文件在基线读取后被删除重建。注意两点边界：

- 守卫不是锁：基线校验通过后、写入点前的外部改动仍可能漏检（`mtime` 精度还受文件系统时间戳粒度限制，FAT 系为秒级）。提示文案写「**可能**已被外部修改」，不要写「已被修改」。
- 应用侧 `fs.stat` → `fs.write` 两步自查**不构成保护**（中间窗口照样被覆盖），这正是框架守卫要消除的模式；接线后应退役自查，改由守卫拒绝＋`conflict` 分流。

### 修法

前端按 `code` 分支处理 `conflict`（不要解析 detail 做程序分支）：

1. 重新 `fs.read` 获取新基线与新内容；
2. 向用户展示冲突（保留磁盘版本与编辑器版本双选项，或至少明示将被覆盖）；
3. 用户确认后重发写请求——覆盖意图去掉守卫或 `if_exists:"overwrite"`，继续防冲突则带刷新后的 `expect_mtime`。

与「没权限/磁盘满」的分流：那两类是 `failed`（detail 含平台错误），不是 `conflict`；`invalid_argument` 表示守卫字段值本身写错了（非枚举字符串、负数、小数、引号串）。

### 验证

- 外部编辑器改动目标文件后再触发应用保存：收到 `conflict`，磁盘内容保持外部版本，应用给出冲突提示；
- 不带守卫字段的写请求行为与升级前一致（无条件覆盖）。

相关：[API 参考 · 文件系统命令集](api.md) · 设计稿 `docs/fs-write-guard.md`

## 窗口读数与 DPI awareness：外部脚本读到的尺寸和应用设置不一致

### 症状

- 150% 缩放下外部探针读到的窗口尺寸约为期望值的 2/3（客户区 560x680 被读成 ÷1.5 后的值），或同一窗口两个探针读数不一致；
- 应用侧 `client_size()` 与框架设置值吻合，只有第三方工具/验收脚本的读数偏差。

### 根因

- awareness 不为 Per-Monitor 的进程读取 per-monitor-aware 窗口时，坐标与尺寸被 GDI **虚拟化**：整窗读数统一除以 scale factor。H255 实测（#18③）：150% 缩放下 unaware 探针与 PMv2 探针读同一窗，差值恰为 ÷1.5、逐位吻合。
- 框架 Win32 侧 `WindowOptions::width/height` 与 `client_size()` 是**客户区物理像素**口径：创建时按当时 DPI 反推外框（`AdjustWindowRectExForDpi`），高 DPI 屏 NC 边框变厚、客户区恒定（关于窗 100%→150% 实测恒 560x680）。读数偏差来自观察者的 awareness，不是框架把窗口建小了。

### 修法（验收脚本口径）

1. **探针先声明自身 awareness**，在任何窗口创建/首次 GUI 调用之前：编译探针走 app.manifest `<dpiAwareness>PerMonitorV2</dpiAwareness>`；无 manifest 的场景在进程入口第一句 P/Invoke `SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)`（返回 `false`＝该进程此前已有声明，本进程读数不可信，需换独立进程重跑）。
2. **跨 awareness 读数不作像素判据**：两探针差值恰为 ÷/×scale 时先归因 awareness 混读；像素判据只取 PMv2 探针读数或框架 `client_size()`。
3. **`CW_USEDEFAULT` 级联偏移不写死**：默认级进步长随 DPI 放大（H255 实测 100%→150%：26→38），属系统行为，验收按相对判据或改用显式位置。

### 未定归因（勿写死结论）

- 排障现场出现过的 `459x679`：双轴比约 0.82/1.00，双机两档（100%/150%）复跑均未再现；awareness 混读是唯一已知的「单一因子整窗缩放」机制，但解释不了双轴比不匹配任一单一因子。发布机重跑原探针（同时记录探针自身 awareness 声明与 `GetDpiForWindow` 读数）后再定论。

### 验证

- 声明 PerMonitorV2 的探针读同窗：客户区读数与框架 `client_size()`、与设置值逐项一致；
- 同机对同一窗口用未声明 awareness 的对照探针读数：比值等于 scale factor。

相关：[API 参考 · 窗口尺寸语义](api.md) · 设计稿 `docs/about-window-win-dual-dpi.md`


## 关闭副窗后主窗冻结：末窗退出语义（狗粮 #21）

### 症状

- 主窗存活期间关闭任一副窗（如默认关于窗）后，主窗可见但完全无响应：页面不再刷新、命令不再执行、`post` 的任务永不运行；进程仍在、无崩溃。
- 托盘常驻应用（`exit_on_last_window_closed=false`）关窗后本应驻留，却同样全冻。

### 根因

- 修复前的 win32/x11gtk 后端在**任意**框架顶层窗销毁时无条件请求退出消息循环（win32 `WM_DESTROY` 直接 `PostQuitMessage(0)`；x11gtk destroy 信号直接 `gtk_main_quit()`）。run 循环收到退出请求后返回，但进程不结束——于是消息泵停摆、窗口残留在屏幕上「冻结」。
- 这不是死锁，是主循环已经退出：后续所有依赖 UI 线程的调用（命令、事件、`post`）都堆在队列里无人消费。

### 修法

1. **升级 fenestra 至含 #21 修复的版本**：三后端统一为「末窗销毁才退」契约（见 [api.md 末窗退出语义](api.md)）。
2. 依赖旧行为（关任意窗即退）的调用方改为显式 `quit()` 或 `window.quit` 命令——框架不猜应用意图。
3. 托盘常驻类应用置 `exit_on_last_window_closed=false`（默认 YES），此时任何窗销毁都不触发退出，退出只能显式发起。

### 验证

- 主窗＋关于窗并存 → 关闭关于窗 → 主窗仍可交互、`post` 任务可执行；
- 关闭最后一个框架顶层窗 → `run()` 正常返回 0；
- 契约测试：`win32_window_lifetime` / `gtk_platform_lifetime`（真实窗＋真实消息循环；后者无 X 显示返回 77 跳过）。注意 PostQuitMessage 的 WM_QUIT 会滞留队列直到排空，「销毁后同栈嵌套 post」不能作为存活判据——测试须在泵启动前销毁、跨线程延迟投递（见设计稿 `docs/window-lifetime-quit.md` 真机轮勘正）。

相关：[API 参考 · 末窗退出语义](api.md) · 设计稿 `docs/window-lifetime-quit.md`

## 开机自启：开关查询结果与系统实际行为不一致

### 症状

- 应用调用 `app.autostart_set`（或 `set_autostart(true)`）返回成功，但注销重登后没有拉起；
- 或 `app.autostart_get` 返回 `{"enabled":true}`，用户在「登录项」里却找不到该应用；
- 或反过来：用户已在系统设置里关掉开关，应用查询仍是旧值（若应用侧自存了缓存）。

### 根因

- **框架侧从不缓存**：`autostart_enabled()` / `app.autostart_get` 每次回读注册表 / SMAppService / 桌面文件真状态。读到旧值先排查应用自己是否把 set 结果存成了内存/配置态。
- **企业策略拦截**：HKCU Run 可被 GPO 登录后清杀；macOS 登录项可被 MDM 描述文件锁定。契约明写「set 成功 ≠ 系统一定拉起」，框架如实报告写入成功，拉起与否归策略。
- **macOS RequiresApproval**：`SMAppServiceStatusRequiresApproval` 映射为 `true`＝「已登记、待批准」，能否拉起以用户在「系统设置 → 通用 → 登录项」批准为准——这不是 bug，是如实分档。
- **exe 搬移/换装**：Win 回读按路径大小写不敏感比对、Linux 按 `Exec` 首 token 与 `/proc/self/exe` 比对——指向其他 exe 如实报 `false`，框架不静默改写用户注册表值/桌面项。

### 修法

1. 以 `app.autostart_get` 的回读为准渲染 UI，不要在应用侧另存一份自启布尔值。
2. 企业环境受策略清杀时，改由安装器写入（HKLM 或受管控通道），应用侧只读展示。
3. mac 上引导用户到「登录项」批准（`RequiresApproval` 态），或接受「不拉起」为预期结果。
4. args 依赖方注意：macOS 拉起不带参数（SMAppService 能力边界），带参拉起只在 Win/Linux 成立。

### 验证

- `app.autostart_set {"enable":true}` 后：Win `reg query HKCU\Software\Microsoft\Windows\CurrentVersion\Run /v <app_id>` 回读值存在且指向本 exe；mac 系统设置登录项出现该应用；Linux `cat ~/.config/autostart/<app_id>.desktop` 的 `Exec` 首 token 为本 exe。
- 手动删除系统侧登记（reg delete / 登录项关 / rm 桌面项）后，下一次 `app.autostart_get` 必须立即翻为 `false`——回读锚点见 `tests/autostart_test.cpp`（缓存变异必红）。

相关：[API 参考 · 开机自启](api.md) · 能力矩阵 §3.13

## 窗口重启后位置没恢复 / 恢复到屏幕外（WP3）

### 症状

- 配置了窗口状态持久化，重启后位置仍是创建参数默认值；
- 恢复后窗口标题栏完全不可见；
- 或事件里出现 `window.state_restored {"clamped":true}` 且窗口被挪到屏幕中央。

### 根因

- **路径未配置**：`RuntimeConfig.window_state_file` 为空＝整个特性关闭（裁决 C：
  路径由应用给），不恢复也不快照，且完全静默。
- **损坏整体回落**：`version` 不符 / 任一记录非法 / 文件解析失败＝一条都不应用
  （绝不半应用），日志 `window.state_corrupted`（`reason` 区分
  `store_load_failed` / `entry_invalid`）。外部工具改过该文件、或降级安装了
  旧版框架，都会命中此档。
- **clamped=true 是预期行为不是失败**：快照矩形在所有显示器 work area 上的
  可抓条交集都 < 64px（拔掉副屏、改分辨率后常见），框架平移到主屏 work area
  中央重新落位。
- **快照没写成**：非 UI 线程触发退出/关窗持久化会跳过（日志
  `window.state_persist_skipped` `wrong_thread`）；全量重写要求至少一条有效
  几何，一条都读不到时保留旧文件。

### 修法

1. 先确认 `window_state_file` 落在应用可写目录（建议 userData 下），文件已生成
   且退出后有 `window.0` 键。
2. 出现 `window.state_corrupted`：删除该文件即回默认；跨版本升级注意
   `version` 字段（当前 =1），框架绝不静默兼容旧版形状。
3. 多屏/远程桌面场景「每次都被居中」＝work area 读数与真实布局不符（X11 无
   EWMH WM 时 `work_*` 保持 0、回落全屏几何），属如实降级；需要更严格判据时
   由应用侧经 `window.apply_state` 自行控制落位。
4. 关闭装配期恢复但保留快照：`restore_on_start=false`，应用在页面就绪后调
   `window.get_state` 无意义（那是实时几何），应自行读文件不可行（框架私有）——
   正确做法是应用记下上次 `window.state_restored` 的时机语义，或经
   `window.apply_state` 显式恢复自有状态。

### 验证

- 起窗→移动→退出：状态文件更新（`window.state_saved`）；重启→`window.state_restored`
  且位置复现。
- 往文件里写一条 `"version":99` 再启动：整体回落默认＋`window.state_corrupted`
  日志，一条都不应用。

相关：[API 参考 · 窗口状态持久化](api.md) · 能力矩阵 §3.14 · 设计稿 §3.3

## 无边框窗拖不动 / 缩放条失灵 / 透明不生效（WP4）

### 症状

- `frameless` 窗按住任何区域都拖不动，或只有边缘能拖；
- 透明配置后窗口仍不透明；Win 上出现「黑底」而不是镂空；
- 无边框后无法贴边吸附（Win）或无法缩放（X11）。

### 根因

- **拖拽区未提交或提交坐标口径错**：`window.set_drag_regions` 的矩形＝客户区
  **物理像素**；前端直接提交 `getBoundingClientRect()`（CSS 像素）在高 DPI 下会
  整体偏小，命中不到。须乘 `window.devicePixelRatio`。
- **事件被 WebView 吞掉**：`-webkit-app-region` 不被支持（裁决 D②），指针事件
  落在 WebView 子窗/网页区域时到不了原生 hit-test——前端须在可拖元素 `mousedown`
  调 `window.start_drag` 兜底（三端都走平台模态拖环）。
- **空表＝全客户区不可拖**（只有外圈缩放条可用）：这是替换语义下的设计口径，
  不是 bug；可拖区域必须显式提交。
- **透明回落分档**：Win 需 DWM 合成开启（RDP/老系统常关闭）才套 `WS_EX_LAYERED`；
  X11 需合成器在位才有 RGBA visual；不满足时保持不透明——可观察、不崩。
  Win 上 WebView2 运行时过旧（无 `Controller2`）时控制器背景不透明，页面未绘区
  透出的是 WebView 底色而非桌面。
- **mac 形态是「透明标题栏」**：非字面 borderless（保 Cmd+W/菜单键路由），
  标题栏区域仍在（视觉透明），`movableByWindowBackground` 对 WebView 区域无效，
  拖动同样走 `start_drag`。
- **X11 部分 WM 拒绝无边框 resize**：`begin_resize_drag` 无效果＝如实降级档；
  Win 侧贴边吸附依赖保留的 `WS_THICKFRAME`（`resizable=false` 时不保留，无吸附
  属预期）。

### 修法

1. 用 `window.set_drag_regions` 回读语义排查：先提交单条覆盖全窗的矩形确认链路
   通，再收回真实工具栏区域；按钮位置从矩形中拆洞。
2. 透明不生效先查平台前提（DWM/合成器），再查 WebView 背景链路；框架不假装
   成功——回落形态就是最终形态。
3. 无边框窗仍要可缩放：`WindowOptions.resizable=true`（Win 保留 `WS_THICKFRAME`
   判据源），缩放条宽度取系统边框厚度（Win）/ 6px 窄抓手（X11）。

### 验证

- 提交拖拽区后按住工具栏拖动＝整窗移动；按住网页区域＝`start_drag` 生效；
  按住 6px/系统厚度边缘＝八向缩放。
- `frameless:false, transparent:false` 默认形态与旧版行为逐字节一致（回归锚＝
  `tests/window_frameless_test.cpp` 的 create 记账表）。

相关：[API 参考 · 无边框窗口与透明](api.md) · 能力矩阵 §3.15 · 设计稿 §3.4

## shell.*/http.fetch 回 not_found：不是白名单没命中，是命令面不存在（#9）

### 症状

- 前端调 `shell.execute`/`http.fetch` 回 **`not_found`**；换成已在白名单里的程序也一样；
- 应用代码里明明调用了 `register_shell_commands(...)`，运行时却查无此命令。

### 根因

- 白名单以 **Fenestra.toml 为唯一生效来源**：`Runtime` 只在存在 `[[shell.allowed]]` /
  `[http] allowed_hosts` 声明时才注册命令——**配置没写＝命令不存在**，网关回 `not_found`。
  代码直调 `register_*` 只是库级逃生门（自建宿主场景），走 `Runtime` 装配时与配置
  **不 merge**，「代码声明了就能用」是误解。
- 与 `forbidden` 分界：命令已注册、但 `program` 不在白名单或参数不匹配模板＝`forbidden`
  （detail 点名条目 name）；整条命令未注册＝`not_found`。回错码说明查错了层。

### 修法

1. 工程根 `Fenestra.toml` 补声明（`fns init` 新工程已随带注释态样例，解注释即可）；
2. 单独授予能力：`[permissions] allow = "shell.execute, http.fetch"`（默认拒绝，
   白名单命中不等于 capability 已授）；
3. 无配置文件的宿主直接调 `register_shell_commands/register_http_commands`，并自行
   `security().allow(...)`。

## shell 参数总被拒 / http.fetch 重定向被拦（#9）

### 症状

- 白名单条目在，但常规调用仍回 `forbidden`「参数不匹配模板」；
- Windows 上裸命令名（`git`、`where`）回「不存在或不可执行」；
- `http.fetch` 对已放开的 host 发起请求，却因一跳 `Location` 被 `forbidden`。

### 根因

- **参数模板是全等匹配**：字面段须逐字相等、段数一致，`{n}` 只接受一个 argv token；
  多传/少传/字面段大小写不同都会拒。占位必须写成 `{非负整数}`（`{}`、`{a}` 在配置期
  就报错）。
- **裸命令名默认拒绝**：`resolve` 默认 `fixed`＝`path` 原样定位；要 PATH 查找必须显式
  `resolve = "path"`（防 PATH 逃逸是设计口径）。`$APPDIR` 前缀须配
  `[[package.resources]]` 让 `fns build` 真正把 sidecar 落盘，否则执行期 NotFound。
- **重定向逐跳复验**：三平台传输层的自动跟随已关闭，`http.fetch` 每跳 `Location` 都按
  `[http] allowed_hosts` 的精确 origin（scheme://host[:port]）复验，未声明即断环并回
  `forbidden`（≤5 跳）。这是代理白名单，与 `[security].allowed_connect_origins`
  （CSP 页内直连）互不隐含——放开一边不影响另一边。

### 验证

- 拒绝 detail 是三要素形态（哪个键、什么状态、怎么改），可直接对回配置行；
- 行为判据用例：`tests/shell_commands_test.cpp`（模板匹配全分支表驱动）与
  `tests/http_commands_test.cpp`（逐跳拦截环）。

相关：[API 参考 · 内置 shell/HTTP 命令集](api.md) · 能力矩阵 §3.16/§3.17 · 设计稿 `docs/shell-http-commands.md`
