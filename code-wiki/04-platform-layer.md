# 平台抽象层（src/platform/）

> 接口真源：`include/fns/kernel/platform.h`；实现分布：`src/platform/{windows,macos,linux,null}/` 与 `src/platform/http/`。

平台层把窗口、WebView、系统集成等 OS 相关能力收口到一个纯虚接口 `Platform` 之后，内核（`src/kernel/`）只依赖该接口，不直接触碰任何 Win32/Cocoa/GTK API。

## 1. Platform 接口（`include/fns/kernel/platform.h`）

### 1.1 窗口与生命周期（纯虚）

| 方法 | 职责 | 行 |
| ---- | ---- | ---- |
| `info()` | 返回 `PlatformInfo{name, webview, supported}` | :66（结构 :23-27） |
| `create_window(const WindowOptions&)` | 创建原生窗口 | :67 |
| `create_webview(Window&)` | 在窗口上挂 WebView | :68 |
| `run()` | 进入平台主循环，返回退出码 | :80 |
| `quit()` | 请求退出；任一线程可直调，run 未启动时置旗 | :85 |
| `post(std::function<void()>)` | 投递任务到 UI 线程 | :142 |

### 1.2 WebView / 线程（虚函数，带默认实现）

- `configure_webview_user_data(app_id, override_dir)`：默认忽略，仅 WebView2 使用（:73-77）
- `running_on_ui_thread()`：默认 true（无头环境按 UI 线程处理，:147）
- `simulate_webview_crash(WebView&)`：默认 false（:151-154）
- `simulate_file_drop(...)`：默认 false，仅 Windows 实现（:158-162）

### 1.3 退出与会话结束

- `set_exit_on_last_window_closed(bool)`：默认忽略（语义注释 :88-93）
- `set_quit_request_handler` / `quit_guard_supported()`：默认 false，仅 macOS 实现（:96-107）
- `set_session_end_handler(SessionEndHandler)` / `session_end_query_supported()`：默认 false；**只有 Win32 能在 Query 阶段否决**（:110-117）；`SessionEndPhase/Reason/Info` 定义于 :46-57
- `request_app_terminate()`（:121）；`confirm_dialog` / `confirm_save_dialog`：默认退化为二选一（:125-138）

### 1.4 系统集成（默认全部"不支持"，各平台按需 override）

无障碍（:166-167）、托盘（:172-178）、通知（:180）、剪贴板 text/html/png（:182-189）、钥匙串（:191-195）、菜单栏（:197）、深链接/文件打开运行期推送（:202-212，仅 macOS）、文件对话框（:216-219）、全局快捷键（:221-237）、开机自启（:239-260）。

### 1.5 工厂与自由函数

- `make_null_platform()`（:264）、`make_win32_platform()` / `make_cocoa_platform()` / `make_x11_platform()`（:268-270）。声明无条件存在；头文件注释中"当前均为占位实现"是历史遗留口径，实际三平台均有真实后端（见 §2），选择逻辑见 §5。
- `platform_command_line_args(argc, argv)`（:272-276）：Windows 经 `GetCommandLineW + CommandLineToArgvW` 取 UTF-8（修复双击中文路径 ANSI 代码页损坏），POSIX 直拷 argv。

## 2. 后端类与工厂定义

| 后端 | 类 | 工厂定义 | WebView 引擎 |
| ---- | ---- | ---- | ---- |
| Windows | `Win32Platform : win32_detail::AccessibilityPlatformBase`（`src/platform/windows/win32_platform.cpp:46`，构造时 STA `CoInitializeEx` :51） | `make_win32_platform()` @ `win32_platform.cpp:390` | WebView2（`Win32WebView`，`win32_webview.cpp`） |
| macOS | `CocoaPlatform`（`src/platform/macos/cocoa_platform.mm`，`info()={"cocoa","wkwebview",true}` :251） | `make_cocoa_platform()` @ `cocoa_platform.mm:486` | WKWebView（`CocoaWebView`，`cocoa_webview.mm`） |
| Linux | `X11Platform : gtk_detail::AccessibilityPlatformBase`（`src/platform/linux/x11_platform_gtk.cpp:26`，`gtk_init_check` :28） | 真实：`make_x11_platform()` @ `x11_platform_gtk.cpp:303`；stub：`x11_platform.cpp:7-9`（`detail::StubPlatform("x11","webkitgtk")`） | WebKitGTK（`GtkWebView`，`x11_webview.cpp`） |
| 无头 | `NullPlatform` / `NullWindow` / `NullWebView`（`src/platform/null/null_platform.cpp:67/11/28`，`info()={"null","none",true}` :69；`post` 就地执行 :83-87；实现 `simulate_webview_crash` :91-102） | `make_null_platform()` :107 | 无 |
| 占位 | `StubPlatform`（`src/platform/stub_platform.h:12-36`：create_window/webview 返回 NotSupported，run 返回 0） | — | 无 |

## 3. 三平台能力对应矩阵

√ = override 实现；— = 吃接口默认（降级）。行号出自各平台主文件。

| 能力 | win32 | cocoa | x11gtk |
| ---- | ---- | ---- | ---- |
| create_window / run / quit / post | √ `win32_platform.cpp:61/92/116/126`（消息泵 + `Win32TaskQueue`） | √ :253/287/300/314 | √ `x11_platform_gtk.cpp:39/77/95/115`（`g_idle_add`） |
| running_on_ui_thread | √ :110 | √ :324 | √ :88 |
| configure_webview_user_data | √ :87-90（`environment_host()`） | —（无此概念） | — |
| exit_on_last_window_closed | √ :129（WM_DESTROY 存活窗集合） | √ :190（`NSWindowWillClose`，排除 `TUINS*` 输入法窗 :96-108） | √ :93（`windows_` 空集判定） |
| quit 拦截（Cmd+Q 类） | — | √ :198-213（`quit_guard_supported()=true`） | — |
| session_end | √ :199-202（`WM_QUERYENDSESSION`，可 Query 否决） | — | √ :110（`x11_session.cpp`：SIGTERM/logind/GTK query-end，不可否决） |
| confirm/save 对话框 | √ :204/:254 | √ :221/:231（`cocoa_dialog.mm`） | √ :190/:213（`x11_dialog_gtk.cpp`） |
| 文件对话框 | √ :312-314 | √ :428-430 | √ :242-244 |
| simulate_webview_crash | √ :130 | √ :328 | √ :130 |
| simulate_file_drop | √ :142（合成 CF_HDROP 走 IDropTarget） | — | — |
| 无障碍 | √ 基类 `win32_accessibility.cpp` | √ :389-401 直接 override | √ 基类 `x11_accessibility_gtk.cpp` |
| 托盘/通知/剪贴板/钥匙串/菜单栏 | √ :147-186 委托 `Win32System`（`win32_system.cpp`；剪贴板 `win32_system_clipboard.cpp`；凭据 `CredWriteW/CredReadW/CredDeleteW` `win32_system.cpp:302-324`） | √ :341-380 委托 `CocoaSystem`（`cocoa_system.mm`：NSStatusBar / UNUserNotification / Keychain `SecItem*` :378-409） | √ :143-182 委托 `SystemIntegration`（`x11_system_gtk.cpp`：`GtkStatusIcon` :92-170、`notify-send` :193-199、libsecret 仅 `FNS_HAVE_LIBSECRET` :9-27） |
| 深链接/文件打开运行期推送 | —（协议启动走新进程命令行 + 单实例转发，`platform.h:202-212`） | √ :417-426（AppleEvent `kAEGetURL`/`kAEOpenDocuments`，`cocoa_deeplink.mm`） | — |
| 全局快捷键 | √ :323-328（`RegisterHotKey`，`win32_hotkey.cpp:130`） | √ :439-444（`CGEventTapCreate` 会话级旁听，`cocoa_hotkey.mm:128-140`） | √ :253-258（`XGrabKey` + GDK 过滤，`x11_hotkey_gtk.cpp:209`） |
| 开机自启 | √ :331-336（HKCU `...\CurrentVersion\Run`，`win32_autostart.cpp:10,72-77`） | √ :451-455（`SMAppService.mainApp`，macOS 13+，忽略 extra_args，`cocoa_autostart.mm:13-48`） | √ :261-266（`$XDG_CONFIG_HOME/autostart/<app_id>.desktop`，`x11_autostart_gtk.cpp:29-42`） |

## 4. 各平台关键机制

### 4.1 app:// 资源协议拦截（三路径同语义）

命中 AssetProvider → 200 + 按扩展名推断 MIME；未命中 → 站点 `404.html` 回退 → 404。

- **WebView2**：`CoreWebView2CustomSchemeRegistration(L"app")`，`TreatAsSecure=TRUE`、`HasAuthorityComponent=TRUE`（`src/platform/windows/webview2_environment.h:85-96`）；`AddWebResourceRequestedFilter(L"app://*", ALL)` + `add_WebResourceRequested`（`src/platform/windows/webview2_asset.cpp:116-140`），`handle_request` 经 `asset_path_from_url` / `load_asset_or_404` 回包（`:71-113`）；解绑在 `win32_webview.cpp:165`。
- **WKWebView**：`setURLSchemeHandler:forURLScheme:@"app"`（`src/platform/macos/cocoa_webview.mm:30`），handler 为 `FnsAssetHandler`（`cocoa_delegates.h:15-64`）；`loadHTMLString` baseURL `app://localhost/`（`cocoa_webview.mm:99`）。
- **WebKitGTK**：`webkit_web_context_register_uri_scheme(context, "app", ...)`（`src/platform/linux/x11_webview.cpp:35`），handler `:196-221` 用 `webkit_uri_scheme_request_finish(_error)`；基址同为 `app://localhost/`（:55）。
- 内核侧 URL→路径解析与 CSP 注入：`src/kernel/asset.cpp:198`（`kScheme="app://"`）、`src/kernel/csp.cpp:88-95`。

### 4.2 渲染进程崩溃回调

- WebView2 `add_ProcessFailed`（BROWSER/RENDER/RENDER_UNRESPONSIVE/FRAME_RENDER 四类）→ `notify_crash()`（`src/platform/windows/win32_webview.cpp:245-264`）
- WKWebView `webViewWebContentProcessDidTerminate` → `on_crash`（`src/platform/macos/cocoa_delegates.h:93-103`）
- WebKitGTK `web-process-terminated`（`src/platform/linux/x11_webview.cpp:31, 186-192`）

进程级崩溃报告（`src/kernel/crash.cpp`）见 [02 内核层](02-kernel.md)。

### 4.3 单实例（注意：实现位于 `src/kernel/` 而非平台层）

- Windows：命名互斥体 `Local\Fenestra.<app_id>` 判重（`CreateMutexW` + `ERROR_ALREADY_EXISTS`，`src/kernel/single_instance_win32.cpp:94-105`）+ `CreateNamedPipeW` 双工管道转发后续实例命令行（:110-155）；消息 = 4 字节大端长度 + 体，上限 `kMaxInstancePayload`（:66-75）。
- POSIX（mac/linux 共用）：临时目录 `fenestra-<id>.lock` 文件 `flock(LOCK_EX|LOCK_NB)` 判重（`src/kernel/single_instance_posix.cpp:110-133`）+ `AF_UNIX` 套接字 `fenestra-<id>.sock` 转发（:136-180）；锁/监听 fd 全部 `FD_CLOEXEC`（:36-37），保证 updater `execv` 重启后不误判 Secondary。
- 通道抽象 `single_instance_channel.h`；门面 `SingleInstance`（`src/kernel/single_instance.cpp:70-128`）；Runtime 接线 `src/kernel/instance_runtime.cpp:77-106`。

### 4.4 文件命名规律

- Windows：`win32_*` 为平台/系统面，`webview2_*` 为 WebView 引擎面。
- macOS：全部 `cocoa_*.mm`（ObjC++；部分纯声明头 `.h` 如 `cocoa_app_terminate.h`）。
- Linux：`x11_*`，依赖 GTK 的文件带 `_gtk` 中缀。
- 三平台 WebView 按功能同构拆分四件套：`*_webview_{drop,pdf,eval,edit}`。
- 共用辅助：`src/platform/webview_csp.h`（CSP 违规采集脚本与归一化）、`src/platform/webview_accessibility.h`。

## 5. 后端选择逻辑

**运行期没有后端探测/选择**——平台后端在编译期定死，分两层：

1. **应用层**：`fns init` 模板与仓库示例用预处理三分支选择工厂（`tools/cli/src/templates_project.cpp:55-59`、`examples/platform_factory.h:10-17`）：

   ```cpp
   #if defined(_WIN32)   → make_win32_platform()
   #elif defined(__APPLE__) → make_cocoa_platform()
   #else                 → make_x11_platform()
   ```

2. **CMake 目标层**（根 `CMakeLists.txt`）：
   - `fns_platform_null` 恒构建（:543-545）。
   - `if(WIN32)` → `fns_platform_win32`（源清单 :554-568，链 `WebView2Loader.dll.lib/ole32/oleaut32` :572-573；辅助函数 `fns_copy_webview2_loader`、`fns_make_gui_app` :577-591）；alias `fns_platform`（:593）。
   - `elseif(APPLE)` → `fns_platform_cocoa`（:602-616；多数 `.mm` 强制 `-fobjc-arc` :617-627；链 Cocoa/WebKit/Security/CoreServices/ApplicationServices/UTType/ServiceManagement :628-630）；alias :634。
   - `else()` Linux：`pkg_check_modules(WEBKITGTK ... webkit2gtk-4.1)`（:639）+ WebKitGTK 2.44 头迁移探测（:644-663）→ 命中则编真实后端并定义 `FNS_X11_REAL=1`，可选 libsecret → `FNS_HAVE_LIBSECRET=1`（:699-730）；**未安装开发包时自动回退只编 stub** `x11_platform.cpp`（:732-734，配置期输出 "X11 backend: stub"）；alias :738。
   - `FNS_X11_REAL` 的消费者：`tests/platform_stub_test.cpp:10/49` 按宏分档断言真实/stub 行为。

## 6. HTTP 传输层（`src/platform/http/`）

统一实现 `include/fns/kernel/http_transport.h` 的 `HttpTransport`（`class HttpTransport` :84-96，send/stream 两路；`make_system_http_transport()` 声明于 :100），供内核 `http_commands` 与 `updater` 共用（v2 的 `updater/src/http_system.cpp` 只是把模块自己的 `HttpClient` 适配到本接口，UA＝`fenestra-updater/2.0`（`updater/src/http_system.cpp:13`）、重定向上限 20 跳（:14，逐请求设在 :32），不传 `timeout_ms`＝取平台层默认）。编译期由 CMake 选择单文件（`CMakeLists.txt:210-237`，产出静态库 `fns_http` :239-245）：

| 文件 | 守卫 | 后端 | 要点 |
| ---- | ---- | ---- | ---- |
| `http_winhttp.cpp` | `#ifdef _WIN32`（:4） | WinHTTP | 64 KiB 读块（:27）；**进程级共享会话 `SharedSession`**（UA `fenestra-http/1.0`，:62-80）——根修 winhttp.dll 每会话滞留内核 Event 的句柄泄漏；工厂 :347 |
| `http_apple.mm` | `#ifdef __APPLE__`（:5） | NSURLSession | TLS 走系统；`FnsHttpDelegate` 单委托同时服务 send/stream，按 `manual_redirects` 裁决 3xx（:36-77）；CMake 强制 ARC（:206-209）；工厂 :268 |
| `http_curl.cpp` | `#if !defined(_WIN32) && !defined(__APPLE__)`（:5） | libcurl | `StreamState`：stop_token 取消、非 200 零交付契约、`max_bytes` 截断（:22-30）；工厂 :230 |
| `http_none.cpp` | 同 curl 守卫（:5） | 占位 | `UnsupportedHttpTransport` 全接口返回 `HttpError::UnsupportedPlatform`（:14-25）；CMake 在 `CURL_FOUND` 为假时用它替换 curl（:219-221） |
