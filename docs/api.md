# Fenestra API 参考

本文按头文件整理对外 API。所有内核类型位于 `fns::kernel`，帧协议位于 `fns::ipc`，命令运行时位于 `fns`，可选更新模块位于 `fns::updater`。默认构建只编译内核与平台层；更新模块需 `-DFENESTRA_ENABLE_UPDATER=ON`。

## 1. 快速上手

```cpp
#include "fns/kernel/app.h"

fns::kernel::RuntimeConfig config;
config.start_url = "app://localhost/index.html";
config.window.title = "My App";

fns::kernel::App app(config, fns::kernel::make_win32_platform()); // 或 make_cocoa_platform / make_x11_platform / make_null_platform
if (!app.initialize()) {
    return 1;
}
app.security().allow("greet");          // 默认拒绝，需显式放行
app.commands().add({"greet", "greet", fns::kernel::ExecOn::Worker, 30000, false, false, false,
                    [](std::string_view) -> fns::kernel::CommandResult {
                        return std::string("hello");
                    }});
return app.run();
```

`App` 是 `Runtime` 的薄门面；需要多窗口、托盘、剪贴板等能力时直接使用 `Runtime`。

## 2. 基础类型（`fns/kernel/status.h`）

```cpp
enum class Status { Ok, NotSupported, InvalidArgument, NotFound, Forbidden, Failed };
template <class T> using Result = std::expected<T, Status>;
```

平台后端未实现某项能力时统一返回 `NotSupported`，调用方无需按平台分支处理。

## 3. 组合根（`fns/kernel/runtime.h`、`app.h`）

### RuntimeConfig

| 字段 | 类型 | 说明 |
| ---- | ---- | ---- |
| `window` | `WindowOptions` | 主窗口尺寸、标题、是否可缩放 |
| `exit_on_last_window_closed` | `bool` | 最后一个窗口关闭后是否退出主循环，默认 `true`；托盘常驻类应用可设为 `false` |
| `intercept_app_quit` | `bool` | 兼容模式：macOS 应用级退出时只发布 `app.quit_requested`；默认 `false`，与 `quit_guard` 同时配置时后者优先 |
| `quit_guard` | `QuitGuardOptions` | 框架默认退出确认流程，`enabled` 默认 `false`；注册 `save` 后为「保存 / 不保存 / 取消」三选一，否则降级为二选一；macOS 覆盖 Cmd+Q 等普通退出，Windows 覆盖可取消的 `WM_QUERYENDSESSION` |
| `guard_session_end` | `bool` | 系统会话结束是否复用 `quit_guard` 的 dirty 判定与确认框，默认 `true`；关闭后只发布 `app.session_end`，Windows Query 默认放行 |
| `app_id` / `webview_user_data_dir` | `std::string` | 应用标识与 WebView2 用户数据目录覆盖；`app_id` 为空时依次回退 `crash_app_id`、`fenestra` |
| `about` | `AboutOptions` | 关于页品牌、版本、更新状态、附加字段、链接/动作与自定义页面；未配置也可打开默认关于页 |
| `start_url` / `start_html` | `std::string` | 首屏目标；HTML 优先于 URL |
| `asset_root` | `std::filesystem::path` | 目录资源根，非空时装配目录资源提供者 |
| `asset_provider` | `std::shared_ptr<AssetProvider>` | 自定义资源提供者，优先级高于 `asset_root` |
| `dev_reload` | `bool` | 资源目录指纹变化时重载（也可用 `FNS_DEV_RELOAD`） |
| `content_security_policy` | `std::string` | `app://` HTML 的 CSP，默认 `kDefaultCsp` |
| `allowed_connect_origins` | `std::vector<std::string>` | `connect-src` 外部源白名单，默认空；仅接受 http/https 精确 origin |
| `strict_csp` | `bool` | 强制生产 CSP（开发态也不放宽）；环境变量 `FNS_STRICT_CSP` 同样生效 |
| `csp_inline_html` | `bool` | 是否向内联 HTML 注入 CSP meta，默认关闭 |
| `dev_metrics_panel` | `bool` | 每窗口叠加实时指标浮层 |
| `webview_auto_restart` | `bool` | 渲染进程崩溃后自动重建，默认开启 |
| `webview_max_restarts` | `unsigned` | 单窗口重建次数上限，默认 3，防崩溃循环 |
| `ipc_workers` | `unsigned` | Worker 命令线程池大小；0 表示按硬件并发度取 2..8 |
| `single_instance_id` | `std::string` | 非空时启用单实例；第二个进程转发命令行后退出 |
| `startup_args` | `std::vector<std::string>` | 启动命令行（一般来自 `argv`），二次启动时转发给首个实例 |
| `deep_link_scheme` | `std::string` | 深链接 scheme（如 `fenestra`），非空时解析并发布 `deep_link.opened` |
| `openable_extensions` | `std::vector<std::string>` | 可打开文件扩展名（大小写/前导点不敏感）：Windows/Linux 冷启动或二次实例转发的绝对路径命中此清单时，框架自动派生 `file.opened`；与进程内 `register_file_association` 登记清单合并为主源，两者皆空时不识别文件（不猜），仅发 `instance.forwarded` 由应用自解析 |
| `activate_on_forward` | `bool` | 收到转发命令行后是否激活主窗口，默认开启 |
| `accessibility` | `AccessibilityOptions` | 启动时应用的可访问名称/角色、WebView 名称与 Tab 焦点循环 |
| `forward_accessibility_preferences` | `bool` | 把屏幕阅读器/高对比度/减少动画偏好注入 WebView，默认开启 |
| `crash_handler_enabled` | `bool` | 安装全局崩溃处理器，默认开启 |
| `crash_dump_dir` | `std::filesystem::path` | 崩溃报告目录；为空时只写 stderr，不落文件 |
| `crash_app_id` | `std::string` | 崩溃报告中的应用标识，默认 `fenestra`；为空时禁用处理器 |
| `crash_app_version` | `std::string` | 崩溃报告中的应用版本；为空时使用内核 `kVersionString` |

环境变量 `FNS_DEV_ASSETS` 非空时会覆盖 `asset_root` / `asset_provider`，便于前端热调试。

`allowed_connect_origins` 由 `normalize_connect_origin` 校验后追加到 `connect-src`：拒绝路径、查询串、凭据、通配符、IPv6 与非法端口；非法项静默忽略。默认空表示维持 `connect-src 'self'`。

外部源白名单与导航拦截共用 `fns/kernel/url_policy.h` 这一套 URL 策略引擎：`parse_url` 统一解析 scheme/host/port，`normalize_connect_origin` 负责 CSP 白名单校验，`should_open_in_system_browser` 负责导航判定。因此两处对“什么算外部地址、什么算回环地址”的判断始终一致。

导航策略：`http(s)` 的非回环地址与 `mailto:`/`tel:` 交由系统浏览器打开（Windows `NavigationStarting`、Linux `decide-policy`、macOS `decidePolicyForNavigationAction`），`app:`、`about:`、`blob:`、`data:`、`file:` 与回环开发地址留在应用内。`target="_blank"`/`window.open` 在 Windows 走 `NewWindowRequested`：外链转交系统浏览器，其余拦截（`Handled=TRUE`）。资源未命中时由 `load_asset_or_404` 回退到站点根目录的 `404.html`；不存在该页面时返回 404 文本。Windows 主文档回退到 404 页时，`NavigationCompleted.IsSuccess=false`（HTTP 404）会被修正为成功，避免应用误判加载失败。

两点边界说明：宿主主动发起的导航（例如原生代码调用 `WebView::load_url`）不转交系统浏览器，这是有意行为，只有页面内用户触发的导航才按外链策略处理；`app://` 没有子页基路径语义，资源始终以资源根为基准解析，属于已知限制，不支持把应用挂在某个 URL 前缀下再使用根相对路径。

### Runtime

| 方法 | 说明 |
| ---- | ---- |
| `bool initialize()` | 创建主窗口、WebView、IPC 桥与资源提供者 |
| `Window* create_window(const WindowOptions&, std::string_view start_url = {})` | 追加窗口；返回指针在 Runtime 生命周期内有效 |
| `int run()` / `void quit()` | 进入/退出平台主循环；未初始化时 `run()` 返回非零。`quit()` 任一线程可直调：主循环已起＝停循环（不销毁窗），未起＝置旗、随后的 `run()` 直返 0；fire-and-forget，不同步等待兑现（三实后端同契约，狗粮 #22） |
| `commands() / events() / security() / assets() / platform()` | 子系统访问器；`events()` 在 `initialize` 之前即可用于订阅 `crash.recovered` / `deep_link.opened` 等启动事件 |
| `window() / webview() / ipc()` | 第一个窗口及其附属对象 |
| `window_count() / window_at(i) / webview_at(i)` | 多窗口访问，越界返回 `nullptr` |
| `set_window_title(i, title)` | 同步更新平台窗口标题与 Runtime 缓存；`quit_guard` 的窗口名和崩溃诊断使用后者，越界返回 false |
| `focus_window(i) / set_window_parent() / set_window_modal()` | 焦点与层级；Runtime 记录最近聚焦的窗口作为外部打开目标 |
| `deliver_topic_to_window(i, topic, payload)` | EventBus 仍发布一次，同时只向指定窗口的 IPC 桥发送事件；越界时只发布 EventBus。须在平台 UI 线程调用（Worker 命令经 `platform().post` 转投）；应用层 flush（如更新保存确认）与内核外部事件共用此入口 |
| `close_window(i)` | 关闭指定窗口（绕过 `window.close_requested` 拦截）；越界返回 false |
| `claim_instance() / instance_state()` | 单实例判定：`Primary` 继续启动，`Secondary` 已转发命令行应直接退出 0，`Disabled` 未配置 |
| `release_single_instance()` | relaunch 前让位（`external-events.md` §13.1）：停监听 + 放锁，幂等，随后 `claim_instance()` 可重新竞取。Windows 的 `CreateProcessW` 必须先让位（新进程会撞存活互斥体被误判 Secondary）；POSIX 靠 execv + `FD_CLOEXEC` 天然释放，统一口径仍先放。让位后若不 relaunch 而继续运行，单实例保护缺失且监听不自动恢复 |
| `enable_deep_link_events()` | 安装平台原生深链接入口（macOS AppleEvent，运行期 URL 直达 `deep_link.opened`）；Windows/Linux 返回 `NotSupported` 属设计边界——协议启动会拉起第二个实例，深链接 URL 随命令行经单实例转发解析（`instance.forwarded` → `deep_link.opened`），无需原生监听；前提是已配置 `single_instance_id`，未配置时第二次启动会独立成新进程、URL 丢失 |
| `enable_file_open_events()` | 安装平台原生文件打开入口（macOS `kAEOpenDocuments`，Finder 双击 / `open -a` 直达 `file.opened`）；Windows/Linux 返回 `NotSupported` 属设计边界——双击文档拉起第二个实例，路径随 `startup_args` 经单实例转发，命中 `openable_extensions` / 已登记文件关联的绝对路径由框架 classify 后定向发布 `file.opened`（扩展名清单皆空时不识别，只发 `instance.forwarded` 由应用自解析）；建议在 `initialize()` 之前调用 |
| `take_pending_documents()` | 取走启动阶段缓冲的打开文档（绝对路径数组）——`take_pending_external_events(FileOpen)` 的兼容薄壳。页面事件监听通常晚于系统投递，前端就绪后调用一次补齐；取走后该类别停止缓冲，之后新文档只走 `file.opened` |
| `take_pending_external_events(kind?)` | 取走冷启动期间缓冲的外部事件（深链接 / 文件打开 / 转发批），`kind` 省略表示全部；每类独立"读后即清 + drained 置位"，每类缓冲上限 32（溢出丢最旧并记 `external.pending_overflow` 告警）。见 `docs/external-events.md` §4 |
| `about()` | 关于页数据与自定义页面服务；配置见 `AboutOptions`，内置命令见下文 |
| `tray()` | 首次调用按平台创建托盘图标 |
| `notify() / set_clipboard_text() / clipboard_text()` | 系统通知与纯文本剪贴板 |
| `set_clipboard_html(html, plain_text = {}) / clipboard_html()` | HTML 剪贴板；`plain_text` 非空时同时写入纯文本 |
| `set_clipboard_image_png(png) / clipboard_image_png()` | PNG 图片剪贴板；空图片直接拒绝 |
| `eval_script(script, callback, index = 0)` | 执行脚本并异步回传 `EvalResult{ok,value,error}`，`value` 为 JSON 文本 |
| `export_pdf(path, callback = {}, index = 0)` | 页面直接导出 PDF 到指定路径，不弹打印对话框 |
| `set_file_drop_handler(callback, index = 0)` | 注册拖放文件回调；Windows 启用后接管 OLE 拖放并同时向页面发送 `file_drop` JSON 消息 |
| `perform_standard_edit(command, index = 0)` | 执行标准编辑命令（撤销/剪切/复制/粘贴/全选等） |
| `show_file_dialog(options, callback, index = 0)` | 文件对话框（打开/多选/保存/选目录）；**必须在 UI 线程调用**，Worker 线程调用会返回 `false` 并记录 `dialog.wrong_thread`，命令应标注 `FNS_COMMAND_ARGS(thread = "main")`；选项非法、窗口不存在或平台不支持返回 `false` 且不触发回调；受理后回调在平台 UI 线程恰触发一次，取消时 `confirmed=false`。诊断需求用下行 |
| `request_file_dialog(options, callback, index = 0)` | 诊断版对话框入口，返回 `std::expected<void, CommandError>`：线程误用回独立错误码 `wrong_thread`（detail 给出改法），非法选项/空回调 `invalid_argument`、窗口缺失 `not_found`、平台不支持 `not_supported`，各带发生了什么+具体值+改哪里的三要素 detail。Worker 命令等待用户应答配合 `interactive = true` 豁免超时。确认（`confirmed=true`）时 `result.paths` 先逐条登记进 `fs_temporary_scope()` 再回调应用，见「对话框逐文件临时放行」 |
| `dialog_supported()` | 文件对话框能力是否可用 |
| `hotkey_supported() / register_hotkey(id, combo, on_hit) / unregister_hotkey(id) / hotkeys()` | 全局快捷键注册表（#8 WP1）：UI 亲和，非 UI 线程注册回 `WrongThread`；命中回调与 `hotkey.pressed` 统一 post 回 UI 线程；语法/平台边界/命令面见 §5「全局快捷键」 |
| `autostart_supported() / set_autostart(enable, extra_args) / autostart_enabled()` | 开机自启（#8 WP2）：UI 线程收口（非 UI 回 `WrongThread`／`nullopt`）；`enabled()` 一律回读注册表/登录项/桌面文件真状态，绝不内存缓存；`set` 成功 ≠ 系统一定拉起（GPO/MDM 可拦截）；语义与命令面见 §5「开机自启」 |
| `print_page()` | 打印首个窗口页面 |
| `set_secret() / secret() / delete_secret()` | 系统钥匙串读写，不支持的平台返回 `false` / `nullopt` |
| `set_menu_bar(Menu) / menu_bar()` | 为全部窗口安装应用菜单栏 |
| `bool restart_webview(std::size_t index)` | 重建指定窗口 WebView 并重载最后导航目标 |
| `unsigned webview_restart_count(std::size_t index)` | 已发生重建次数 |
| `last_crash()` | 上次启动留下的最近一条崩溃记录（`CrashRecord{path, json}`），未启用或无记录为 `nullopt` |
| `std::string_view content_security_policy() const` | 初始化后实际生效的 CSP |
| `accessibility_support() / accessibility_preferences()` | 平台无障碍能力与最近一次系统偏好快照 |
| `apply_accessibility(AccessibilityOptions, index = 0)` | 设置窗口/WebView 可访问名称、角色与 Tab 焦点循环；不受支持返回 `NotSupported` |
| `focus_webview(index = 0)` | 把键盘焦点移入 WebView |
| `refresh_accessibility()` | 重新读取系统偏好、发布 `accessibility.changed` 并推送到全部 WebView |
| `about() / show_about_window() / refresh_about_window()` | 关于页数据、打开窗口与重渲染；配置见 `AboutOptions` |
| `set_window_dirty(i, dirty) / window_dirty(i)` | 每窗口 dirty 标记，供 `quit_guard` 与 `app.session_end` 的同步确认使用；配置 `is_dirty` 回调时以回调为准 |

崩溃隔离：平台检测到渲染进程退出后回调 `WebView::on_crashed`，Runtime 发布 `webview.crashed` 事件（payload 为窗口索引），并在配置允许时按要求重建 WebView、IPC 桥与指标面板后重载最近一次导航目标；超过 `webview_max_restarts` 后只记录 `webview.restart_exhausted` 日志，不再重建。

WebView 重建：`restart_webview` 按“指标面板 → IPC 桥 → WebView”的顺序析构再重建，并重载 `last_url` / `last_html`。Windows 的 WebView2 环境为进程级共享，销毁时先摘除全部 `remove_*` 事件处理器与 `app://` 资源过滤器，再 `Close` 控制器并释放接口，避免反复重建累积句柄与 `msedgewebview2` 子进程。重建后旧的 `webview()` / `ipc()` 指针失效，需要重新获取。

单实例：`single_instance_id` 非空时启用。Windows 用命名互斥体判重并监听命名管道，POSIX（Linux/macOS）用临时目录文件锁并监听 UNIX 域套接字；后续实例把 `startup_args` 转发后应直接退出 0（`initialize` 对 `Secondary` / `Failed` 返回 false 且不创建窗口；未显式调用时 `initialize` 会自动调用一次 `claim_instance`）。主实例在 UI 线程按 `activate_on_forward` 激活最近聚焦的存活窗口（无焦点记录时回退 0 号），并只向该窗口投递 `instance.forwarded`（payload 为参数 JSON 数组）。外部事件统一走同一条发布管线（issue #6，设计见 `docs/external-events.md`）：转发参数先逐个匹配 `deep_link_scheme` 发布 `deep_link.opened`（**定向最近聚焦窗口一份，不再广播**），绝对路径命中可打开扩展名清单则派生一批 `file.opened`，原始参数批始终以 `instance.forwarded` 保留。首次启动自带的深链接/文档在 `initialize` 时同管线发布（无 `instance.forwarded`），页面就绪前的事件进 pending 缓冲由 `take_pending_external_events()` 补齐，订阅者应在 `initialize` 之前注册。运行期深链接仅 macOS 通过 `enable_deep_link_events()` 安装 AppleEvent 处理器；Windows/Linux 无运行期推送，返回 `NotSupported`，深链接依赖二次启动命令行转发（协议注册见 `protocol_registration.h`，默认 dry-run）。

文件打开：`enable_file_open_events()` 在 macOS 注册 `kAEOpenDocuments` 处理器，Finder 双击、拖到 Dock 图标或 `open -a <App> file.md` 都以 `file.opened` 发布（payload 为路径 JSON 数组），同时激活最近聚焦的存活窗口，并只向该窗口的 WebView 回传事件帧（EventBus 订阅者仍会收到一次）。系统投递可能早于页面脚本注册监听，事件会先进入待处理队列；前端就绪后调用命令层封装的 `take_pending_documents()` 补齐，之后只消费 `file.opened`。Windows/Linux 无原生运行期推送（返回 `NotSupported`）：文档路径随第二次启动的 `startup_args` 经单实例转发，绝对路径命中可打开扩展名清单（`RuntimeConfig.openable_extensions` 与进程内 `register_file_association` 登记清单合并）时由框架 classify 后**定向发布 `file.opened`**，与 macOS 原生链路同一管线、同一语义；清单皆空时不识别，应用仍从 `instance.forwarded` 或 `startup_args` 自行提取。macOS 应用需在 `Info.plist` 的 `CFBundleDocumentTypes` 声明接受的扩展名，否则 Launch Services 不会投递。

普通窗口关闭拦截：`Window::set_close_request_handler(handler)` armed 后，用户发起的原生关闭（macOS 关闭按钮 / Cmd+W，Windows 标题栏 X / Alt+F4 / `WM_CLOSE`，Linux/GTK 标题栏 X / Alt+F4 / WM 删除协议 `delete-event`）被悬置，Runtime 只向该窗口发布 `window.close_requested`（payload 为 `{"index":N}`，UI 线程触发；EventBus 仍只发布一次）；前端确认后调用内置命令 `window.close`（payload 可省略或 `{"index":N}`，省略时通过 IPC 调用方窗口上下文定位本窗口；capability 同名，需 `security().allow("window.close")`）放行关闭，不调用即视为取消，窗口保持打开。页面可用免授权的 `window.self_info`（`{}` → `{"index":N}`）取得自己的进程内窗口槽位；该索引在窗口重建后保持稳定，但不是跨重启的持久 ID。命令处理器内可用 `current_command_window_index()` 读取本次调用来源，同步、Worker 与 UI 执行路径均有效；直接通过 `commands().invoke` 的后端调用可用第三参数显式提供。窗口成为 key/前台窗口时，Runtime 只把键盘焦点交给该窗口自己的 WebView，`focus_window()` 也会兜底；不会对其他窗口调用 `focus()`。未设置 handler 时关闭行为完全不变。程序化关闭（`Window::close()` / `close_window(index)`）始终绕过拦截。该能力只覆盖普通窗口关闭请求，不覆盖关机、注销等系统会话结束（后者见下文「系统会话结束」）。注意 macOS Cmd+Q 走应用终止流程，不经窗口关闭拦截——需要拦截应用终止时用下面的 `quit_guard`（推荐）或兼容模式 `intercept_app_quit`。

窗口槽位生命周期：窗口**真实关闭**（拦截放行后的 `window.close`、无拦截窗口的红点/X、`Window::close()`）时，平台层经 `Window::set_closed_handler` 恰回调一次（UI 线程）。Runtime 据此同步把槽位置为墓碑：立即失效 about 引用、发布 `window.closed`（`{"index":N}`，EventBus + 存活窗口 IPC 回传），并把资源拆除（指标面板 → IPC 桥 → WebView → 窗口，与 `restart_webview` 同序）投递到平台主线程执行，避免在窗口自身 close 回调栈内销毁后端对象。`windows_` 向量不 erase，**已关闭槽位的 index 永不复用**（与 `window.self_info` 的稳定索引口径一致）；`window_at` / `webview_at` 在拆除完成后返回 `nullptr`，`close_window` / `focus_window` / `restart_webview` / dirty 扫描 / 外部事件目标选择都会跳过已关闭槽位。应用可订阅 `window.closed` 清理自己的按索引状态（如 mdpad 的多窗口过滤）。**平台覆盖（如实）：** 三平台均已接入关闭通知（macOS `windowWillClose` / Windows `WM_DESTROY` / Linux/GTK `destroy`）。验证层级：macOS 有槽位生命周期回归 + 真机多轮验收；Windows 有 `WM_DESTROY` 契约场景（`win32_close_guard` closed 用例，无交互桌面可跑）+ 全量 ctest 67/67 + 真实桌面 e2e 11/11；Linux 有 `destroy` 契约场景（`gtk_window_lifetime`，xvfb）+ 全量 ctest 64/64——GTK 真实桌面会话轮未单独补，两平台不得写成与 macOS 等级的"真机验收"。`Runtime` 析构会先立起令牌，排队中的拆除块不再触碰已析构实例。

应用退出拦截（框架默认流程，推荐）：`RuntimeConfig::quit_guard.enabled = true` 时，框架负责完整流程——遍历当前窗口、找出第一个脏窗口并激活它、弹出确认框。注册了 `quit_guard.save` 时对话框为「保存 / 不保存 / 取消」三选一：保存会同步调用 `save(index)` 处理**全部**脏窗口，任一窗口保存失败则中止退出并保留进程；不保存直接继续退出；取消则中止。未注册 `save` 时明确降级为「不保存 / 取消」二选一，不会提供假装保存成功的按钮。继续退出时框架置 force 标志并重入终止流程（第二次直接放行）。应用提供 dirty 判定、可选同步保存与文案。dirty 有两种来源，任选其一：`quit_guard.is_dirty(index)` 回调（原生侧自有状态，如 mote 的 `EditorController`），或每窗口推入标记 `Runtime::set_window_dirty(index, dirty)` / 内置命令 `window.set_dirty`（payload `{"index":N,"dirty":true|false}`，省略 index 时使用 IPC 调用方窗口，capability 同名，需 `security().allow("window.set_dirty")`；前端派生状态适合这条）。回调优先于推入标记。文案字段 `title / message / save_label / confirm_label / cancel_label` 均可覆盖（三选一时 `confirm_label` 是「不保存」），`include_window_name` 控制是否把窗口标题拼进正文。

**平台覆盖（如实）：** `quit_guard` 的普通应用退出拦截目前只有 macOS 实现（`Platform::quit_guard_supported() == true`），覆盖 Cmd+Q、菜单「退出」、Dock 退出三条路径；它们最终都走 `applicationShouldTerminate:`。注册 `save` 后这些路径弹出与关窗一致的「保存 / 不保存 / 取消」三选一；未注册时只有「不保存 / 取消」。普通窗口关闭（包括关闭最后一个窗口）不经过 `quit_guard`：窗口关闭流程归应用，应用可通过 `window.close_requested` 或自行接管原生窗口关闭回调完成确认；最后一个窗口关闭触发的终止由框架 force 放行，不再二次询问。因此 Cmd+Q／Dock 退出与关最后一个窗口的确认形态可以不同，这是有意的流程分工，不是状态不一致。Windows/Linux 没有等价的系统级「退出应用」手势，不会 arm 普通 `quit_guard`（`initialize` 记录 `quit_guard.unsupported`）；窗口关闭（`WM_CLOSE` / GTK `delete-event`）仍由上面的窗口关闭拦截覆盖。系统发起的会话结束（关机/注销/登出/SIGTERM）不属于「应用退出手势」，由下面的 `app.session_end` 单独处理；会话处理器独立安装，Windows 即使 `quit_guard_supported() == false` 也能在 Query 阶段复用 dirty 判定与确认框。

### 系统会话结束（`app.session_end`）

`Runtime::initialize()` 把 `Platform::set_session_end_handler` 接到 `Runtime::on_session_end`。平台在 UI 线程**同步**调用；Runtime 先经 `EventBus` 同步发布 `app.session_end`，payload 为：

```json
{"phase":"query|end","reason":"shutdown|logoff|sigterm|unknown","source":"...","cancelable":true,"critical":false,"proceeding":true}
```

| 字段 | 说明 |
| ---- | ---- |
| `phase` | `query` = 仍可否决的询问阶段，当前仅 Windows `WM_QUERYENDSESSION`；`end` = 最终通知，不能再取消。 |
| `reason` | `shutdown` / `logoff` / `sigterm` / `unknown`。 |
| `source` | 实际来源：`wm_queryendsession`、`wm_endsession`、`gtk_query_end`、`logind_prepare_for_shutdown`、`logind_session_removed`、`sigterm`。 |
| `cancelable` | 仅 Windows Query 且非 `ENDSESSION_CRITICAL` 时为 `true`；Linux 所有来源与 End 阶段恒为 `false`。 |
| `critical` | Windows `ENDSESSION_CRITICAL`；强制结束，即使窗口 dirty 也不能否决。 |
| `proceeding` | Windows `WM_ENDSESSION` 的 `wParam`（`FALSE` 表示本轮结束已被取消）；非 Windows 的 End 恒为 `true`。 |

**哪些能拦住：** 只有 Windows 普通、非 critical 的可取消 Query 阶段能同步否决。`quit_guard.enabled` 与 `RuntimeConfig::guard_session_end`（默认 `true`）同时开启、事件为 `query` 且 `cancelable && !critical && proceeding`、且存在脏窗口时，框架激活第一个脏窗口并调用 `Platform::confirm_save_dialog`（注册了 `quit_guard.save` 时）或 `Platform::confirm_dialog`（未注册时），与普通退出共用 dirty 判定与文案。取消返回 `false`，Win32 对 `WM_QUERYENDSESSION` 回 `FALSE`，本次注销可被否决；选择「保存」时框架同步保存全部脏窗口，保存失败同样否决，保存成功或选择「不保存」则返回 `true`。系统会继续发 `WM_ENDSESSION`，框架**不会**在 Query 内自行退出，以免跳过最终收尾通知。`ENDSESSION_CRITICAL` 即使处理器返回 `false` 也放行。`guard_session_end = false` 时只发事件，Windows Query 默认放行；`EventBus` 订阅回调没有返回值，不能替代同步确认。确认框优先运行时探测 `TaskDialogIndirect`，不可用时回退 `MessageBox`；后者只定制标题和正文，按钮仍是系统本地化的「是 / 否 / 取消」（三选一）或「确定 / 取消」（二选一）。

**哪些只能落盘后仍被终止：** End 阶段与 Linux 的所有来源都只提供一次同步收尾窗口，不能承诺取消。注册了 `quit_guard.save` 时，框架在 `end` 且 `proceeding=true` 时自动同步保存全部脏窗口（不弹框）；保存失败只记录 `quit_guard.save_failed`，不会也不能阻止系统结束。Windows 的 `WM_ENDSESSION(TRUE)` 之后窗口进入已关闭状态，随后可能的 `WM_CLOSE` 直接销毁，不再触发 `window.close_requested`；`WM_ENDSESSION(FALSE)`（本轮取消）不改变普通关闭行为。确认真实注销、重启的 `ENDSESSION(TRUE)` 后，验收程序均未再收到 `WM_CLOSE` / `WM_DESTROY`，不能依赖普通窗口关闭或 Runtime 析构完成保存。Linux 上 `gtk_query_end`、logind `PrepareForShutdown` / `SessionRemoved` 全部按 `end` 上报（`cancelable=false`），SIGTERM 在发布事件后调用 `Runtime::quit()` 结束主循环；系统/会话管理器仍可能终止进程，未保存内容是否真正落盘取决于应用在事件回调里同步完成的工作。`Platform::session_end_query_supported()` 仅 Win32 返回 `true`，可据此决定 UI 文案。

**真机边界（证据与盲区见 [2026-12-03 真机验证记录](verification/session-end-2026-12-03.md)）：** 普通注销 Query 返回 `FALSE` 后，应用存活并约 60 秒后收到 `ENDSESSION(FALSE)`；但一次真实关机中，普通 Query 已返回 `FALSE`，约 5 秒后仍收到带 `ENDSESSION_CRITICAL` 的 `ENDSESSION(TRUE)` 并继续关机，因此不能承诺“Query 返回 FALSE 一定阻止关机”。Debian 测试机实际有 XFCE 桌面（journal 可见 `xfce4-session`）；`gtk_query_end` 目前只有文档记述，命令日志与 journal 中均未找到 `source=gtk_query_end` 的原始记录，不能视为已验证。systemd 真实 `poweroff` 先收到 `logind_prepare_for_shutdown`、再收到 SIGTERM，两次都在 End 回调中同步保存成功；真实重启只找到 `logind_prepare_for_shutdown` 的保存记录，SIGTERM 段落在现存摘录中被截断。这两轮重启/关机均未观察到 GTK `query-end` 或正常 `runtime_exit`。真实 `loginctl terminate-session` 中，仍位于会话 cgroup 的应用先收到 SIGTERM、保存并退出，等不到 `SessionRemoved`；把测试进程移出 cgroup 使其在会话移除后仍存活时，才收到本会话的 `logind_session_removed` 并保存。该通知不代表进程一定退出，也不是所有注销都会到达的可靠收尾点。`SessionRemoved` 按 logind 实际签名 `(s session_id, o object_path)` 解析，并只接受与 `GetSessionByPID` 缓存路径相同的事件。Linux 未实现 logind delay inhibitor，不能用它争取额外的异步保存时间。

**同步边界：** `app.session_end` 在平台 UI 线程经 `EventBus` 同步分发，原生订阅者可以在这里完成真正的文件落盘；前端 `window.__fns.onEvent` 走异步 IPC，**不能**作为「关机前一定写完」或否决的保证。每个 Windows 顶层窗口独立处理 Query，当前没有跨窗口合并确认；但系统是否继续询问取决于前一窗口结果：实测两个脏窗口真实注销时，第一个窗口取消后只出现一次确认，第二个未再收到 Query，约 60 秒后两个窗口都收到 `ENDSESSION(FALSE)`；分别发送合成 Query 且均返回 `TRUE` 时，两个窗口各弹一次确认并各自返回 `TRUE`。系统关机界面仍可能显示“应用正在阻止关机”，用户或系统可以强制结束。`SIGKILL`、断电、崩溃、强制会话清理和超时终止无法保证收到通知或完成写盘；可靠兜底是原生同步保存、定期自动保存与崩溃/未保存恢复。

兼容模式：`RuntimeConfig::intercept_app_quit = true` 保留旧行为——macOS 在 `applicationShouldTerminate:` 悬置后只发布 `app.quit_requested`（payload `{}`），由前端确认并调用内置命令 `app.quit` 放行；放行走 `Runtime::quit()`（停止主循环）。两者同时配置时 `quit_guard` 优先。未接线的应用保持 Cmd+Q 直接退出的原有行为。兼容模式同样只有 macOS 有实际拦截效果；Windows/Linux 即使设置为 `true`，也没有已实现的应用级终止处理器。系统会话结束不走兼容模式，统一由 `app.session_end` 处理。

无障碍：`apply_accessibility` 返回第一个非 `Ok` 的子项状态；`AccessibleRole::Application` 在窗口后端不支持。`forward_accessibility_preferences = true` 时初始化读取系统偏好并以约 1 秒间隔轮询，变化时发布 `accessibility.changed`（payload 为 camelCase JSON），同时把偏好、名称与角色注入 `window.__fnsAccessibility` 与 `documentElement` 的 `data-fns-*` 属性，导航完成后自动重新注入。平台能力按实际机制如实降级：Win32 的 `set_accessible_name` 改写窗口标题（MSAA/UIA 从标题派生名称），`set_accessible_role` 仅接受 `Window`，对话框/警告框角色返回 `NotSupported`，菜单句柄不支持独立名称（`menu_accessible_names = false`，屏幕阅读器读取菜单文本）；macOS 用 `NSAccessibilityLabel` 与 `NSAccessibilitySubrole`（Dialog/SystemDialog）表达；Linux 通过 ATK 设置角色，`Application` 角色不支持。应用应先查询 `accessibility_support()` 再决定降级路径，不要假定所有子项都成功。

`App` 转发 `initialize / run / claim_instance / instance_state / enable_deep_link_events / enable_file_open_events / take_pending_documents / commands / events / security / assets / about`，以及 `accessibility_support / accessibility_preferences / apply_accessibility / focus_webview / refresh_accessibility`；其余窗口、对话框、剪贴板等能力直接使用 `Runtime`。

## 4. 窗口、WebView 与平台

### Window（`fns/kernel/window.h`）

```cpp
struct WindowOptions { std::string title = "Fenestra"; int width = 1280; int height = 800; bool resizable = true; bool frameless = false; bool transparent = false; };
struct Extent { int width = 0; int height = 0; };

class Window {
    virtual void show() = 0;
    virtual void hide() = 0;
    virtual void close() = 0;
    virtual bool is_open() const = 0;
    virtual void set_title(std::string_view) = 0;
    virtual Extent client_size() const;
    virtual WindowState get_state() const;   // 物理像素几何（WP3，默认由 client_size 派生）
    WindowStateApplyResult apply_state(const WindowState&);  // 先 clamp 再交后端（非虚，落点在 apply_state_raw）
    virtual void focus();
    virtual void set_close_request_handler(std::function<void()> handler);  // armed 后用户关闭被悬置
    virtual void set_focus_handler(std::function<void()> handler);  // 窗口成为关键/前台窗口
    virtual bool set_parent(Window* parent);   // 传 nullptr 解除
    virtual bool set_modal(bool modal);
    virtual Status set_accessible_name(std::string_view);  // 不支持返回 NotSupported
    virtual Status set_accessible_role(AccessibleRole);    // Window/Dialog/Alert/Application
    virtual Status set_drag_regions(std::vector<Rect>);    // WP4：替换语义，空表＝全客户区不可拖
    virtual Status start_drag();   // 前端 mousedown 兜底拖拽，不支持返回 NotSupported
    virtual Status maximize();     // WP4：绿钮/ShowWindow 语义，不支持返回 NotSupported
    virtual Status unmaximize();
    const std::vector<Rect>& drag_regions() const;  // 命令面回读与后端 hit-test 事件流共用
};
```

尺寸语义：`WindowOptions::width/height`（主窗口 `RuntimeConfig::window` 与框架内置窗口同款，如默认关于窗为 560x680，`runtime_about.cpp:106-107`）约定为**客户区尺寸**而非外框尺寸，单位随平台建窗口径：Win32 为物理像素，创建时按当时系统 DPI 由客户区反推外框（`AdjustWindowRectExForDpi(..., GetDpiForSystem())`，`win32_window.h:311`）——高 DPI 屏 NC 边框变厚、客户区读数恒定（H255 实测关于窗 100%→150% 缩放 `client_size()` 恒为 `560x680`，#18③）；macOS/GTK 为逻辑点（`gtk_window_set_default_size` / contentRect）。`client_size()` 返回同口径读数；用外部工具核对像素时，观察者 DPI awareness 与被测窗口不一致会得到 ÷scale 的虚拟化读数，验收与排查口径见 [troubleshooting.md](troubleshooting.md)「窗口读数与 DPI awareness」。

末窗退出语义（三后端统一契约，狗粮 #21）：任一框架顶层窗关闭（`close()` / 用户点 X）只把该窗从平台存活集合摘除，**仅当无其余存活框架顶层窗且 `exit_on_last_window_closed` 为 YES（默认）时主循环才退出**。win32 在 `WM_DESTROY` 经平台存活窗集合判定、x11gtk 在 destroy 信号按 `windows_` 空集判定、cocoa 经真窗口枚举（排除 IME 辅助窗）。修复前 win32/x11gtk 为「关任意窗即退」——`exit_on_last_window_closed=false`（托盘常驻）或副窗（如关于窗）关闭后需继续运行的应用必须依赖本契约。显式 `quit()` / `window.quit` 命令不受存活集合影响，始终退出；未经平台 `create_window` 装配的裸窗口保持旧语义。WebView2 宿主 `SoWB_*`、IME 幻影窗不入存活集合。排查见 [troubleshooting.md](troubleshooting.md)「关闭副窗后主窗冻结」。

### WebView（`fns/kernel/webview.h`）

| 方法 | 说明 |
| ---- | ---- |
| `load_url` / `load_html` | 导航；WebView2/WKWebView 在就绪前会缓存最后一次请求 |
| `eval` | 执行脚本，不回传结果 |
| `eval_with_result(script, cb)` | 按表达式求值并异步回传 `EvalResult`；`value` 为 JSON 文本，支持时等待 Promise |
| `export_pdf(path, cb = {})` | 直接导出 PDF 到指定路径，不弹打印对话框 |
| `print` | 默认执行 `window.print()` |
| `resize` | 与宿主窗口客户区同步 |
| `on_navigation_completed(cb(bool))` / `on_message(cb(string_view))` | 后注册覆盖先注册；宿主注册 `on_message` 会顶掉该窗口的内核 IPC 桥（见下「消息通道鉴别与归属」） |
| `on_crashed(cb())` | 渲染进程异常退出；不支持的后端静默忽略 |
| `set_file_drop_handler(cb(paths))` | 拖入文件时回传真实绝对路径；Windows 同时向页面 post `file_drop` JSON；不支持返回 `NotSupported` |
| `perform_standard_edit(command)` | 走原生编辑通道执行撤销/剪切/复制/粘贴/全选等 |
| `post_text` | 向下行发送纯文本（IPC 帧的 Base64） |
| `set_asset_provider` | 绑定 `app://` 拦截，provider 生命周期需长于 WebView |
| `set_file_drop_enabled` | 是否允许拖入文件，不支持时返回 `false` |
| `set_accessible_name` | Web 内容的可访问名称，不支持时返回 `NotSupported` |
| `focus_webview` | 把键盘焦点移入 Web 内容（Tab 进入页面） |
| `set_tab_cycle` | Tab 焦点在页面内首尾循环，关闭时使用原生绕出 |

回调类型：`NavigationCallback`、`MessageCallback`、`CrashCallback`、`EvalCallback`、`PdfExportCallback`、`FileDropCallback`。

#### 消息通道鉴别与归属（宿主责任，#14）

`on_message` 是**共享的裸文本通道**：内核不鉴别来源、不提供消息的 source/frame URL，也不保证只投递页面消息。同一条通道上已知存在这些书写者：

| 书写者 | 形态 | 归属 |
| ------ | ---- | ---- |
| 官方前端客户端 `fns/frontend/ipc_client.h` | Base64 编码的 IPC 帧（魔数 `FNS1`，`include/fns/ipc/frame.h:8`） | 内核消费；非帧文本走 `reject()`（`src/kernel/ipc_bridge.cpp:268-272`，回 `bad_request`＋warn） |
| `eval_with_result` 回传（**仅 Windows**） | `fnsEval:<id>:ok:` / `:err:`，由脚本自身 postMessage（`src/platform/windows/win32_webview_eval.cpp:36-40`） | 平台层先吃掉（`win32_webview_eval.cpp:45-52`，`win32_webview.cpp:229-236`），不投递宿主。macOS/Linux 走原生异步回调，不占通道（`src/platform/macos/cocoa_webview_eval.mm:29`、`src/platform/linux/x11_webview_eval.cpp:9`） |
| CSP 违规上报 | `fnsCsp:<json>`（`src/platform/webview_csp.h:34-38`） | Windows 与页面消息**共用**通道，平台层先归一化为诊断事件；macOS 走独立的 `fnsDiag` handler（注册 `src/platform/macos/cocoa_webview.mm:36`，消费 `:61-63`），不混流 |
| 页面无前缀 `postMessage` | 任意文本 | **全部投递给宿主回调**——页面自身、页面里的第三方脚本、以及宿主自己注入的探针脚本，三者不可区分 |

拖放不是本通道的书写者：原生 drop 走 `set_file_drop_handler` 回调，同时向页面 `PostWebMessageAsJson`（`src/platform/windows/win32_webview_drop.cpp:173-179`）；只有页面自己把它回传时，才以上表最后一行的形态出现。

**单订阅者硬约束**（比命名空间更要紧）：`WebView::on_message` 每个实例只有一个回调槽（`include/fns/kernel/webview.h:106`；四后端一律 `message_cb_ = std::move(callback)`——`src/platform/windows/win32_webview.cpp:116`、`src/platform/macos/cocoa_webview.mm:115`、`src/platform/linux/x11_webview.cpp:72`、`src/platform/null/null_platform.cpp:43`），即后注册覆盖先注册。而 `Runtime` 每个窗口无条件建内核 IPC 桥，桥在构造函数里就占住这个槽（`src/kernel/runtime.cpp:326-333`、`src/kernel/ipc_bridge.cpp:50-52`）。因此宿主注册自己的 `on_message` ＝**静默顶掉该窗口的内核 IPC**：不报错、不告警，只是 `ipc_client` 的调用全部无响应（mote 与 xiaotu 站点外壳都是有意选择「只要裸通道、不用内核 IPC」）；反过来，页面消息若先被内核桥收到，只会命中 `reject()`，宿主拿不到。两者要兼得，目前只能在宿主回调里自行按前缀分流并手动转喂，框架未提供该原语。

所以**宿主必须自带命名空间与序号（代际）守卫**，否则任意来源、任意页面、任意时刻迟到的消息都能推进宿主状态机。两种已实测形态，按宿主的会话语义选择：**代际守卫**（长会话应用）`<app-ns>:<generation>:<payload>`，代际不符即丢弃——参照 mote `Shell::onRawMessage`（`mote` 仓 `shell/fenestra_win/mote_fenestra_win_window.inc:156-179`，注册点同文件 `:17`，发送侧 `mote_fenestra_win_page.cpp:35`）；**阶段序号守卫**（一次性验证/自测流程）`<app-ns>:<seq>:<payload>`，序号与宿主预期严格相等才推进，并把拒收条数落进报告——参照 xiaotu 站点外壳（`site` 仓 `fenestra-desktop` 分支 `desktop/src/main.cpp` 的 `probe_message()` 与 `desktop/README.md`「消息通道鉴别契约」节，含金路＋两条变异实测）。

两条纪律：其一，序号解析要连**位数**一起限（页内输入一律按攻击面处理），否则超长数字串在整型解析处溢出——mote 靠 `std::stoull` 抛 `out_of_range` 兜住（`mote_fenestra_win_window.inc:166-173`），站点外壳靠显式 9 位上限。其二，页侧发送按平台分支：Windows 走 `chrome.webview.postMessage`，macOS/Linux 走 `webkit.messageHandlers.fns.postMessage`（handler 注册见 `src/platform/macos/cocoa_webview.mm:31`、`src/platform/linux/x11_webview.cpp:17`）；只写 `chrome.webview` 的宿主在 macOS/Linux 上一条回执都收不到，症状是「页面没跑」而不是报错（实测判例）。

**为什么不收进框架**（#14 评估结论）：命名空间与代际语义属于应用（有的宿主就是要接收页面自定的任意消息），内核无法代答「哪些消息合法」；真正的缺口是**通道单订阅**而非缺前缀过滤——加一个 `on_message(namespace)` 重载只会把「两个注册者互相遮蔽」变成更难查的新坑。故本轮只收口契约与参照实现；后续按「先定设计再实现」另立设计条目，议题＝多订阅/复用原语（注册返回可反注册句柄＋内核保留前缀 `fnsEval:`／`fnsCsp:`／IPC 帧不参与复用＋与 `KernelIpcBridge` 的共存次序）。

### Platform（`fns/kernel/platform.h`）

```cpp
struct PlatformInfo { std::string_view name; std::string_view webview; bool supported; };

struct SessionEndInfo {
    SessionEndPhase phase = SessionEndPhase::End;   // Query / End
    SessionEndReason reason = SessionEndReason::Unknown;  // Unknown / Shutdown / Logoff / Sigterm
    std::string_view source = "unknown";  // wm_queryendsession / gtk_query_end / sigterm 等
    bool cancelable = false;              // 仅 Windows Query 且非 CRITICAL
    bool critical = false;                // Windows ENDSESSION_CRITICAL
    bool proceeding = true;               // 仅 End 有意义（WM_ENDSESSION 的 wParam）
};

class Platform {
    virtual PlatformInfo info() const = 0;
    virtual Result<std::unique_ptr<Window>> create_window(const WindowOptions&) = 0;
    virtual Result<std::unique_ptr<WebView>> create_webview(Window&) = 0;
    virtual void configure_webview_user_data(std::string_view app_id,
                                             std::string_view override_dir);  // 仅 WebView2，须在创建 WebView 前调用
    virtual int run() = 0;
    virtual void quit() = 0;
    virtual void post(std::function<void()> task) = 0;   // 投递到平台主线程
    virtual void set_exit_on_last_window_closed(bool exit);  // 默认 YES
    virtual void set_quit_request_handler(std::function<bool()>);  // 应用级退出（macOS）
    virtual bool quit_guard_supported() const;            // 仅 macOS 为 true
    virtual void request_app_terminate();                 // 确认后重入终止流程
    virtual bool confirm_dialog(Window&, const ConfirmDialogOptions&);  // UI 线程模态二选一
    virtual ConfirmDialogChoice confirm_save_dialog(Window&, const ConfirmDialogOptions&);  // 三选一：保存/不保存/取消
    virtual void set_session_end_handler(SessionEndHandler);  // 系统会话结束（UI 线程同步）
    virtual bool session_end_query_supported() const;     // 能否在 Query 阶段同步否决，仅 Win32
    virtual bool simulate_webview_crash(WebView&);      // 诊断/测试用
    virtual bool simulate_file_drop(WebView&, std::vector<std::string> paths);  // Windows：合成 CF_HDROP
    // 系统集成可选能力：托盘、通知、剪贴板、钥匙串、菜单栏（默认不支持）
    // 剪贴板新增：clipboard_set_html / clipboard_get_html /
    //            clipboard_set_image_png / clipboard_get_image_png（图片统一 PNG 字节）
    // 无障碍可选能力：accessibility_support / accessibility_preferences（默认不支持）
    // 开机自启可选能力（#8 WP2）：configure_autostart / autostart_supported /
    //   set_autostart / autostart_enabled（默认不支持；状态一律回读系统真值）
};
```

工厂：`make_win32_platform()`、`make_cocoa_platform()`、`make_x11_platform()`、`make_null_platform()`。`make_null_platform()` 无副作用，供测试与无头环境使用，`post` 就地执行。

`configure_webview_user_data` 由 `Runtime::initialize` 在创建窗口与 WebView 之前调用：`app_id` 取 `[app].identifier`，为空回退 `[crash].app_id`，再由后端回退 `fenestra`。默认目录为 `%LOCALAPPDATA%\<合法化 app_id>\WebView2`（app_id 仅保留 ASCII 字母、数字与 `. _ -`，其余折叠为 `_`，并避开 Windows 保留设备名）；`override_dir` 为空时使用默认值，相对路径相对 `%LOCALAPPDATA%` 解析，绝对路径原样使用。仅 WebView2 后端生效，其他平台忽略。同一 Windows 用户在不同完整性级别下无法共享同一目录，WebView2 会以 `E_ACCESSDENIED` 初始化失败，`webview.environment_failed` 的 `detail` 会给出完整性级别与 UDF ACL 不兼容的诊断。

### 桌面集成能力矩阵

| 能力 | Windows（Win32 + WebView2） | macOS（Cocoa + WKWebView） | Linux（GTK + WebKitGTK） | null 后端 |
| ---- | ---- | ---- | ---- | ---- |
| `eval_with_result` | 支持；同步值与 Promise 均经消息通道回传 | 支持；`callAsyncJavaScript` 等待 Promise（macOS 11+，旧系统退化为同步求值） | 支持；WebKitGTK 2.40+ 等待 Promise，更早版本退化为同步求值 | `false` |
| HTML 剪贴板 | 支持；`CF_UNICODETEXT` + `HTML Format`（CF_HTML） | 支持；`NSPasteboardTypeHTML` + `NSPasteboardTypeString` | 支持；`text/html` + `UTF8_STRING` | `false` / `nullopt` |
| 图片剪贴板 | 支持；注册 `PNG` 格式（只读取 PNG，不转换 CF_DIB） | 支持；`NSPasteboardTypePNG`，读取时可由 TIFF 转 PNG | 支持；`image/png`，读取时可从其他图像格式转 PNG | `false` / `nullopt` |
| 拖放路径回调 | 支持（按需接管）：调用 `set_file_drop_handler` 后关闭 WebView2 外部拖放，并在渲染子窗口（失败回退父窗口）注册自己的 `IDropTarget`，只接受 `CF_HDROP` | 支持；WKWebView 子类读取拖放 pasteboard 的文件 URL | 支持；读取 `text/uri-list`，页面拖放行为不变 | `NotSupported` |
| PDF 落盘 | 支持；`ICoreWebView2_7::PrintToPdf` | 支持；`createPDFWithConfiguration`（macOS 11+） | 支持；`WebKitPrintOperation` 设置导出文件名 | `false` |
| 标准编辑菜单 | 支持；映射为 WebView 内的 `document.execCommand` | 支持；菜单项直接走 `cut:` / `copy:` / `paste:` / `selectAll:` 等响应链 | 支持；`webkit_web_view_execute_editing_command` | 不适用 |

`NotSupported` 是明确的平台边界，不是“尚未实现”的占位；调用方应据此选择降级路径。

#### Windows 拖放接管细节

> 面向使用者的接入方式与注意事项见 [上手教程 · Windows 文件拖放](getting-started.md#windows-file-drop)；完整故障现象、日志特征、根因与修法见 [故障排查 · Windows 文件拖放无反应](troubleshooting.md#windows-file-drop-noop)。

- 只有调用 `WebView::set_file_drop_handler`（或 `Runtime::set_file_drop_handler`）才会启用；未调用时保持 WebView2 原生拖放行为不变。
- 需要在 WebView2 控制器就绪后调用（例如导航完成回调里）；过早调用会返回 `Failed`。
- 启用时先把 `ICoreWebView2Controller4::AllowExternalDrop` 设为 `FALSE`，再注册一个只接受 `CF_HDROP` 的 `IDropTarget`。
- 注册窗口按“离指针最近”优先：`Chrome_RenderWidgetHostHWND` → `Chrome_WidgetWin_1` → `Chrome_WidgetWin_0` → 控制器父窗口，第一个成功即停止。
  - `AllowExternalDrop(FALSE)` 只能阻止 Chromium 新建拖放目标，拦不住它已经注册在渲染子窗口上的目标；只在父窗口注册时，指针一进入正文区就被子窗口的目标接管并返回 `DROPEFFECT_NONE`（表现为红色禁止光标、`DragEnter` 后立刻 `DragLeave`、永远收不到 `Drop`）。
  - 因此子窗口注册返回 `DRAGDROP_E_ALREADYREGISTERED` 时先 `RevokeDragDrop` 再注册；跨进程窗口（如 `Chrome_WidgetWin_1`）注册失败则继续向上一层退回，最终回退到父窗口。
  - 撤销发生在 `set_file_drop_handler({})`、析构与 WebView 销毁路径，撤销的是实际注册成功的那个窗口，不会留下悬空 target。
- 落点由 `DragQueryFile` 取出真实路径；页面会收到 `PostWebMessageAsJson` 消息：
  ```json
  {"type":"file_drop","paths":["C:\\data\\a.txt","C:\\data\\b.txt"]}
  ```
  C++ 侧 `FileDropCallback` 仍会以同一路径列表触发。
- 代价：启用后页面内原生拖放不可用，包括文本/图片拖入和 HTML5 `dragover` 高亮；这是接管 OLE 拖放的必然结果。启用后不要再调用 `set_file_drop_enabled(true)`，否则 WebView2 会重新抢走拖放。
- 传入空回调会撤销 `IDropTarget` 并恢复 `AllowExternalDrop`。


## 5. 命令与 IPC

### CommandRegistry（`fns/kernel/command.h`）

```cpp
enum class ExecOn { Main, Worker };
using CommandResult  = std::expected<std::string, CommandError>;
using CommandHandler = std::function<CommandResult(std::string_view)>;
struct CommandDescriptor {
    std::string name, capability;
    ExecOn exec_on = ExecOn::Worker;   // 默认 Worker
    int timeout_ms = 30000;
    bool one_way = false;
    bool serial = false;
    bool sync_ok = false;
    CommandHandler handler;
};

bool add(CommandDescriptor);                                  // 重名/空处理器拒绝
bool remove(std::string_view);                                // 插件卸载前清理
const CommandDescriptor* find(std::string_view) const;
CommandResult invoke(std::string_view name, std::string_view payload,
                     std::optional<std::size_t> source_window = {},
                     std::stop_token cancel = {}) const;
void set_runtime(Runtime*, Platform* = nullptr);  // Runtime 构造时自动挂载；Platform 供 Main 命令 marshaling 判定
std::size_t size() const;
std::vector<CommandDescriptor> snapshot() const;              // 按名称升序
```

注册表线程安全；`find` 返回的指针在表未变更期间有效，`invoke` 会把处理器异常统一转为 `Status::Failed` 并携带异常摘要 `detail`。`invoke` 执行期间为处理器安装 `CommandContext`（见下），`runtime` 取 `set_runtime` 挂载值（未挂载为空指针），`window_index` 按 `source_window` 或线程本地继承，`cancel` 默认不可取消。

### 异步执行（`fns/kernel/command_executor.h`）

默认异步：`CommandDescriptor::exec_on` 默认 `ExecOn::Worker`，命令经 `CommandExecutor` 的固定大小线程池执行（`RuntimeConfig::ipc_workers`，0 表示按硬件并发度取 2..8）；结果由平台消息循环切回 UI 线程回包，不阻塞界面。

- 同步快路径：`sync_ok` 仅对 `ExecOn::Worker` 命令生效；为真时桥接层跳过线程池，在 IPC/UI 线程直接调用处理器，适合 `get_window_size` 这类内存级读取，处理器不得阻塞。必须触碰 UI 的命令仍应显式标 `exec_on = ExecOn::Main`。
- 同名串行：`CommandDescriptor::serial = true` 时**同一命令名**不会并发执行，适合串行化同一入口的操作；不同命令名各自持有独立许可，不会互相阻塞。若多个命令共同读写同一资源，需要在处理器内部使用应用级锁，或合并为同一个串行命令。`FNS_COMMAND_ARGS(...)` 支持的属性为 `thread` / `capability` / `timeout_ms` / `sync_ok` / `interactive`；**其余键（含 `serial`）在生成期直接报错**，不再静默忽略——需要 serial 时注册后直接设置描述符。
- 状态机：`Pending -> Running -> Responded / Failed / Cancelled / TimedOut`；`Pending` 或 `Running` 阶段都可能进入 `Cancelled` / `TimedOut`，之后到达的结果一律丢弃。
- 超时：`timeout_ms` 到点后回 `Error("timed_out")`；`timeout_ms <= 0` 表示不设超时。**时限是下界而非硬上界**：超时判定由单条 timer 线程巡检完成，回报不会早于 `timeout_ms`；但若该线程被饿过处理器完成点（核少且共享的 runner 上可观测到），任务已由成功结果终结，回包便是 `Response` 而不是 `timed_out`——终结点不做 deadline 复查。因此 `timeout_ms` 不承诺「必定以 `timed_out` 收场」；需要确定先后次序的用例应把处理器挡在超时点之后（睡眠数倍于时限，或阻塞至断言完成），而不是把时限与处理器耗时设在毫秒级同阶（#25 判例）。`CommandDescriptor::interactive = true`（生成属性 `interactive = true`）表示交互式命令：等待用户应答属正常时长，提交执行器时豁免超时截止，晚到的成功结果仍走统一状态机回包。排队中的同名串行任务同样受超时约束，队首长期占用串行许可不会让后续任务免于超时；超时/取消会从等待队列摘除并释放串行许可。
- 取消：前端中止时发送 `Cancel` 帧（type 5），内核标记 `Cancelled` 并回 `Error("cancelled")`；排队中与运行中的任务都可取消，取消不会抢占已开始的工作线程，只是丢弃其结果。取消与超时同时会对任务置位协作式 `stop_token`（处理器经 `CommandContext::cancel` 感知，可提前退出长等待）；执行器 `stop()` 关停前同样对未终结任务置位取消令牌。
- 上下文注入：命令处理器执行期间可用 `fns::kernel::current_command_context()` 读取 `CommandContext{runtime, window_index, cancel}`——同步（`sync_ok`）、Main 与 Worker 路径均有效，由 `CommandContextScope` 安装并成对还原。Runtime 不再需要应用侧全局指针（狗粮 #9）；`cmdgen` 支持把 `fns::kernel::CommandContext` 声明为命令**首位参数**（自动注入，不进 payload 与 TS 绑定，声明在非首位生成期报错）。窗口来源读取仍提供 `current_command_window_index()` / `CommandWindowScope`。
- 错误传播：所有 Error 帧 payload 统一为 `{"code":"..."}` 错误信封，处理器给出 detail 时升级为 `{"code":"...","detail":"..."}`（`Status` 完整映射为 `invalid_argument` / `not_found` / `forbidden` / `not_supported` / `wrong_thread` / `conflict` / `failed`）；注册表 `invoke`、IPC 桥 Worker 任务与执行器三处 catch 点都会把 `std::exception::what()` 或"非标准异常"写入 detail，异常统一为 `failed`；非法 Base64 或非法帧回 `bad_request` 信封。命令处理器可通过 `fns::kernel::CommandError` 携带 detail。

  **信封决策（2026-12-03，依据 `788561b` 与当前代码）**：内核同步/异步、生成适配器和插件宿主边界不再各用裸 code、`Forbidden` 专属结构或丢弃错误消息；`make_error_envelope` 是 Error 帧信封的唯一构造点，`detail` 非空时才出现并统一转义。`code` 是稳定的机器可读状态，`detail` 是可选诊断文本，不承诺可用于程序分支；不要把 `hint` 加进命令错误 schema。`hint` 只属于 `diagnostic::Event` 的 `{url, reason, hint?}` 字段，用于导航/CSP/资源等诊断事件。Response 帧仍只承载成功结果；前端在兼容窗口内可解析旧裸 code，但新代码必须发送信封。此决策针对 IPC 错误帧，与更新清单的 `manifest.sig` 签名信封不是同一协议。
- 诊断：`CommandExecutor::pending_count()` 返回请求表中尚未回收的任务数，全部终态后应回到 0，可用于排查超时/取消后的记录泄漏。
- `Main` 命令固定落在平台 UI 线程执行（#18②）：调用方已在 UI 线程、注册表未挂平台、或平台尚未进入 `run()` 循环时内联直执行（避免 post-等待自死锁）；**非 UI 线程同步调 Main 命令会经 `Platform::post` 转投并阻塞至 UI 循环泵到该任务**——UI 循环若被应用 handler 阻塞，调用方随之等待，与 IPC 桥 Worker/executor 的既有排队语义一致。由此 `commands().invoke("about.open"/"window.open"/…)` 从 Worker 线程发起也不会再在调用线程建窗。`invoke` 转投时来源窗口随任务钉住（`CommandWindowScope`），UI 线程本地值不受调用线程残留影响。Main 命令执行期间不能接收 Cancel，阻塞型工作请使用默认的 Worker 调度。

### IpcBridge（`fns/kernel/ipc.h`）

```cpp
struct InvokeRequest { std::string method, payload; };
struct InvokeResponse { bool ok; std::string payload; };

std::unique_ptr<IpcBridge> make_kernel_ipc_bridge(
    CommandRegistry&, CapabilityPolicy&, EventBus&, WebView&,
    CommandExecutor* executor = nullptr,
    std::function<void(std::function<void()>)> post_to_ui = {},
    std::optional<std::size_t> window_index = std::nullopt,
    Runtime* runtime = nullptr);
```

`runtime` 为宿主指针（`Runtime` 创建桥时传入 `this`）：Worker 命令处理器执行期间经 `CommandContextScope` 安装上下文，处理器用它取回 Runtime；独立桥/测试可留空，上下文 `runtime` 相应为空。Worker 命令的 `interactive` 描述符在此路径豁免超时。

桥接层把前端消息解码后分发到命令注册表，能力校验由 `CapabilityPolicy` 完成，事件同时投递到 `EventBus` 与页面。`executor` 为空时所有命令在调用线程同步执行，`post_to_ui` 为空时结果直接在调用线程回调——两者都只建议在测试或单线程平台省略。

### 内置文件系统命令集（`fns/kernel/fs_commands.h`）

```cpp
struct FsOptions {
    std::vector<std::filesystem::path> roots;  // 路径白名单；空且无临时表 = 全部拒绝
    std::shared_ptr<FsTemporaryScope> temporary_scope = nullptr;  // 对话框逐文件临时放行表（见下）
    std::uintmax_t max_read_bytes  = 10 * 1024 * 1024;
    std::uintmax_t max_write_bytes = 10 * 1024 * 1024;
    std::size_t max_list_entries   = 10000;
};
int register_fs_commands(CommandRegistry&, const FsOptions& = {});
```

- 命令与线格式：`fs.read {"path"}` → `{path,size,mtime,content}`（`mtime` 为 Unix 毫秒，与 `fs.stat` 同源，作为写侧守卫基线）；`fs.write {"path","content"[,守卫字段]}` → `{path,size}`；`fs.write_atomic {"path","content"[,守卫字段]}` → `{path,size}`；`fs.stat {"path"}` → `{path,exists,type,size,mtime}`（`type` 为 `file` / `dir` / `other` / `none`，`mtime` 为 Unix 毫秒）；`fs.list {"path"}` → `{path,truncated,entries:[{name,type,size}]}`。前端经 `window.__fns.invoke(...)` 或生成绑定调用。
- 能力对接：capability 与命令同名（`fs.read` / `fs.write` / `fs.write_atomic` / `fs.stat` / `fs.list`），`CapabilityPolicy` 默认拒绝，需在 `[permissions] allow`（经 `apply_permission_options` 接线）或 `security().allow()` 显式授予。动词粒度互不覆盖：只授 `fs.read` 不能调 `fs.write`，`fs.list` 需单独授予。
- 最小粒度：`fs.stat` 只回答单个路径的存在性、类型、大小与 mtime，payload 出现 `path` 之外的字段（如 `list` / `entries` / `recursive`）即返回 `invalid_argument`，不具备目录枚举权；枚举仍需单独授予 `fs.list`。
- 原子写：`fs.write_atomic` 先在同目录写临时文件并落盘（`fsync` / `FlushFileBuffers`），再用 `rename` / `MoveFileEx` 替换目标；任一步失败都清理临时文件、目标文件保持原字节，不会留下截断的半成品。
- 写侧守卫（fenestra#19，设计见 `docs/fs-write-guard.md`）：`fs.write` / `fs.write_atomic` 支持三个可选 payload 字段——`if_exists`（`"overwrite"` 默认 / `"fail"`，`fail` 命中已存在路径即拒绝）、`expect_mtime`（Unix 毫秒整数基线）、`expect_size`（字节整数基线）。任一带出即激活守卫，同带多个按 AND 判定；校验在框架内、任何文件系统变更（含建父目录）之前完成，杜绝应用侧 `fs.stat` → `fs.write` 两步 TOCTOU。不满足 → `conflict`（detail 含期望值、实际观测与改法，未写入）；守卫字段值非法 → `invalid_argument`；文件状态或时间戳读不出 → `failed`（未写入）。**不带守卫字段时行为与既有版本逐字节一致（无条件覆盖，legacy 默认）**。守卫是乐观并发检查而非锁：校验通过到写入点之间仍有毫秒级窗口，且 `mtime` 精度受文件系统时间戳粒度限制（FAT 系秒级），消费侧提示文案建议「可能已被外部修改」。
- 路径边界：相对路径按第一个根解析；canonical（含符号链接展开）后必须落在某个根内，越界返回 `forbidden`（detail 指向 `FsOptions::roots` 与临时放行表）；`roots` 为空且未接 `temporary_scope` 时 fail-closed；`roots` 为空但接了 `temporary_scope` 时，绝对路径命中临时表仍可放行（无解析基准的相对路径一律拒绝）。

### 对话框逐文件临时放行（`fns/kernel/fs_scope.h`）

```cpp
class FsTemporaryScope {  // 进程级、线程安全；不可复制，经 shared_ptr 共享
   public:
    static constexpr std::size_t kMaxPaths = 256;  // 超出按登记顺序淘汰最旧条目
    void add(const std::filesystem::path& path);
    void add(const std::vector<std::filesystem::path>& paths);
    bool contains(const std::filesystem::path& path) const;
    std::size_t size() const;
    void clear();
};
// Runtime 侧：std::shared_ptr<FsTemporaryScope> fs_temporary_scope() const;
```

- 语义：文件对话框**确认返回**时，`Runtime::request_file_dialog`（`show_file_dialog` 同路径委托到它）在把结果转发给应用回调**之前**，将 `result.paths` 逐条登记进 Runtime 持有的 `FsTemporaryScope`；取消（`confirmed=false`）不登记任何路径。应用把同一张表接入 `FsOptions::temporary_scope` 后，用户选中的文件立即可被 `fs.*` 命令读写，无需为它授予任何静态 capability，也不产生动态 capability 授予。
- 精确路径：登记与命中都按 canonical 后的精确路径匹配（Windows 额外 ASCII 小写化）。选中目录只放行该目录本身（可 `fs.list`），不级联子文件或兄弟文件；选中一个文件不覆盖同目录其他文件。
- 生命周期：仅本进程有效，不落盘、不跨重启；重启后同一文件再次 `fs.read` 会重新被拒绝。容量上限 `kMaxPaths`，超出 FIFO 淘汰最旧登记。
- 边界：`Runtime::take_pending_documents` / `file.opened` 等外部事件路径**不**自动登记——那是启动参数与深链，不是本次对话框的用户授权。前端 `fs.watch` 类推送不在本节范围（框架尚无文件监视能力，需与运行期推送通道一并设计）。
- 上限：读/写字节数超限返回 `invalid_argument`（detail 指向 `max_read_bytes` / `max_write_bytes`）；`fs.list` 非递归，超过 `max_list_entries` 截断并置 `truncated: true`。
- 调度：五条命令均为 `Worker` + `serial = true`，但串行许可按命令名隔离，因此它只能避免**同一命令**并发执行，不能让 `fs.read`、`fs.write`、`fs.write_atomic`、`fs.stat`、`fs.list` 彼此串行，也不构成跨命令的文件事务或锁。写侧守卫同样不构成锁——它把「检查＋写入」收进同一命令处理器消除两步窗口，但外部程序在守卫通过后、写入点前的改动仍可能漏检（`expect_mtime` 粒度口径见上一条）。
- 路径编码：命令边界约定 UTF-8；Windows 上实现用 `MultiByteToWideChar` / `WideCharToMultiByte` 在原生宽字符与 UTF-8 之间显式转换，绝不把 `path::string()` 的 ACP 窄串直接当 UTF-8。现象、根因与修法见 [上手教程 · Windows 中文路径](getting-started.md#windows-chinese-path) 与 [故障排查 · Windows 中文路径](troubleshooting.md#windows-chinese-path)。

### 内置 shell 命令集（`fns/kernel/shell_commands.h`，内置命令 `shell.execute` / `shell.spawn` / `shell.kill`）

- 配置唯一来源（fenestra#9，设计见 `docs/shell-http-commands.md`）：白名单以 Fenestra.toml `[shell]` 节为**唯一生效来源**。`Runtime` 仅在存在 `[[shell.allowed]]` 声明时注册命令面——**配置没写＝命令不存在＝网关回 `not_found`（未注册语义），而不是注册后逐次校验的 `forbidden`**。应用代码直调 `register_shell_commands(CommandRegistry&, ShellOptions)` 只是库级逃生门（自建宿主/无配置文件场景）；走 `Runtime` 装配时以配置为准，**不与代码侧选项 merge**，防止静默扩权——不要以为代码里声明了就能用。
- 白名单条目 `[[shell.allowed]] = { name, path, args, resolve }`：`name` 即 payload 的 `program` 调用键；`path` 为绝对路径、`$APPDIR` 前缀（注册期展开为应用目录，配 `[package] resources` 捆绑的 sidecar 用）或裸命令名（须显式 `resolve = "path"` 允许 PATH 查找，默认 `fixed`＝按 `path` 原样定位，拒绝 PATH 逃逸）；`args` 为参数模板：字面段逐字相等，`{n}` 占位段（`n` 为非负整数）接受任意单个 argv token。**任何平台都不拼 shell 命令行字符串**——Windows 走 `CreateProcessW` ＋ MSVCRT 宽字符引号转义，POSIX 走 fork＋exec argv 数组；空格/中文/引号/反斜杠注入样例是常驻用例。
- 命令与线格式：`shell.execute {"program","args"[,"timeout_ms"]}` → `{program,exit_code,stdout,stderr,stdout_truncated,stderr_truncated,timed_out}`（stdout/stderr 各自截断于 `shell.max_output_bytes`，默认 256 KiB）；`shell.spawn {"program","args"}` → `{program,pid}`（detached 后台进程，输出丢弃到 `NUL`/`/dev/null`——**只用于后台常驻进程**，需要看输出的场景用 `shell.execute`，`shell.output` 事件是后续账）；`shell.kill {"pid"}` → `{pid,state}`，`state` 为 `killed`（SIGTERM→有界等待→SIGKILL 升级）/ `already-exited`（已回收，返回码不可得）/ `not-managed`（不在本进程 spawn 登记表）。只能 kill 本进程 spawn 登记过的 pid（进程内注册表，重启即失效），杜绝 pid 撞号杀用户进程。
- 超时＝主动杀：handler 自持 deadline（默认 `shell.timeout_ms` 30 s，payload 可覆盖），到点先终止子进程再返回 `timed_out: true`——不是命令执行器「弃迟到结果不杀进程」的契约；`shell.execute` 返回时**直接子进程已杀并回收**（Win `TerminateProcess`＋有界等待；POSIX SIGTERM→有界等待→SIGKILL 逐进程升级，子进程 `setsid` 自持会话）。孙代层后裔（如 `cmd /c` 再派生的进程）不在击杀范围，spawn 侧同理。
- 能力对接：capability 与命令同名，`CapabilityPolicy` 默认拒绝，需在 `[permissions] allow` 显式授予。payload 守卫照 fs 纪律：非法 JSON／未知字段／类型错＝`invalid_argument`，白名单外程序／参数模板不匹配＝`forbidden`，detail 均三要素并点名 `Fenestra.toml [[shell.allowed]] name=...`。
- 调度：三条命令均为 `Worker` + `serial = false`（进程间无共享态，与 fs 的 `serial = true` 不同）。

### 内置 HTTP 命令集（`fns/kernel/http_commands.h`，内置命令 `http.fetch`）

- 配置唯一来源纪律与 shell 完全一致：`[http] allowed_hosts` 为**唯一生效来源**，配置没写＝`http.fetch` 不存在＝网关未注册语义；`register_http_commands(...)` 仅作库级逃生门，与配置不 merge。`allowed_hosts` 逐项按 `normalize_connect_origin` 校验为 `scheme://host[:port]` 精确 origin（http/https，不含路径/查询/凭据）。
- 命令与线格式：`http.fetch {"url"[,"method","headers","body","timeout_ms"]}` → `{status,headers,body,truncated}`。`headers` 须为字符串值的 JSON 对象；响应 headers 同名多值（如 `set-cookie`）合并为数组、其余为字符串（透传不裁 cookie，代理语义不归框架裁定）；`body` 截断于 `[http] max_response_bytes`（默认 2 MiB）并置 `truncated: true`；响应体非法 UTF-8＝`failed`（`response body is not valid UTF-8`，MVP 边界如实）。User-Agent 默认 `fenestra-http/1.0`，payload headers 可覆盖。
- 重定向逐跳校验：三平台传输后端（WinHTTP/curl/NSURLSession）的平台自动跟随已全部关闭，重定向环由命令层驱动——每跳的 `Location` 按 base URL 解析为绝对 URL 后重新过 origin 白名单，≤5 跳；命中未声明 host 或超跳＝`forbidden` 三要素，且不发出对端请求。
- 与 CSP 的关系（必须分清）：`http.fetch` 的 `[http] allowed_hosts` 管**框架代理出站**，`[security].allowed_connect_origins` 管 **webview 页内直连**，是两条独立闸，互不隐含——允许 fetch 不代表放开 CSP，反之亦然。
- 调度：`Worker` + `serial = false`（http 并发是常态）；超时语义同 shell——handler 自持 deadline（payload `timeout_ms` 合法域 1..600000，钳位后生效），到点断连返回 `failed`（detail 点名 `timeout_ms` 与调法），不等执行器弃结果。

### 关于页（`fns/kernel/about.h`）

```cpp
struct AboutBrand { std::string product_name, icon_url, copyright; };
struct AboutUpdateStatus {
    std::string current_version;
    bool has_update = false;
    std::string available_version;
    UpdateCheckResult last_result = UpdateCheckResult::NotChecked;
    std::string last_checked_at;  // ISO-8601 UTC
    std::string last_error;
};
struct AboutInfo {  // 框架级字段：不可变、顺序固定
    std::string app_version, build_number, framework_version, diagnostics_path;
    AboutUpdateStatus update;
};
struct AboutExtraField { std::string label, value, link; };  // 只支持字符串（可附链接）
struct AboutLink { std::string label, url; };
struct AboutAction {
    std::string id, label, command;
    std::function<void()> handler;  // command 与 handler 二选一
};
struct AboutExtensions { std::vector<AboutExtraField> extra_fields; std::vector<AboutLink> links;
                         std::vector<AboutAction> actions; };
struct AboutOptions {
    std::string app_version, build_number;
    std::filesystem::path diagnostics_path;
    AboutBrand brand;
    AboutExtensions extensions;                       // 应用扩展字段、链接与动作
    std::shared_ptr<AboutPage> page;                  // 空 = 默认页
    std::function<AboutUpdateStatus()> update_status; // 空 = 未检查
};
class AboutPage { virtual std::string render(const AboutInfo&, const AboutBrand&,
                                            const AboutExtensions&) const = 0; };
std::unique_ptr<AboutPage> make_default_about_page();
```

- 数据 API：`Runtime::about().info()` / `info_json()`；对应内置命令 `about.info`（capability 同名，默认拒绝），应用可自行渲染。`info_json` 同时包含 `extraFields` / `links` / `actions`（动作只含 id/label/command，不含回调）。
- 默认页面：`make_default_about_page()` 产出完整 HTML，固定展示应用版本、构建号、框架版本、当前版本、更新状态、最近检查与诊断路径；随后按注入顺序展示 `extra_fields`（字符串键值，可带链接），再接链接区与动作区。页面经内置路由 `app://localhost/__fenestra/about.html` 提供，同时提供 `__fenestra/about.css` / `about.js` / `ipc.js`。品牌区为空时整块省略。
- 扩展字段边界：`AboutExtraField` 只有字符串值，最多附带一个链接；不提供任意 widget/组件，避免默认页膨胀成小型 UI 框架。
- 链接区：`AboutLink` 由框架渲染为 `<a>`，语义交给平台导航策略（外链进系统浏览器），框架不预设「官网」等含义。
- 动作区：`AboutAction` 用稳定 `id` 表达；`handler` 在 UI 线程执行，`command` 走命令注册表。框架不解释「检查更新」等语义。默认页动作按钮经 `about.action`（capability 同名，框架初始化时放行）转发 id。
- 刷新边界：应用动作拿到新状态后，用 `Runtime::about().set_update_status(status)`（或重新安装 provider）写回，再调用 `Runtime::refresh_about_window()` 触发默认页重新渲染；框架不替应用执行检查。默认页同时暴露 `window.__fnsAbout.refresh()`，供完全接管刷新的应用驱动。诊断文本在渲染时生成，刷新后复制即为最新状态。
- 可插拔：`AboutOptions::page` 或 `Runtime::about().set_page(...)` 可整体替换默认页面（仅用于确实要换布局的场景）；置空恢复默认实现。
- 打开页面：`Runtime::show_about_window()` 或内置命令 `about.open`（Main 线程，capability 同名）。窗口不经过 `window.close_requested` 拦截。已有仍打开的关于窗时 `show_about_window()` 直接聚焦复用，不再新建槽位；关闭后（`window.closed` 管线）引用自动失效，再次调用会开新窗。复用判定与建窗的线程安全：经命令路径（`about.open`）的并发调用由注册表 Main 命令 marshaling 收口到 UI 线程串行执行，多线程同时发起不再产生两扇关于窗（#18②，契约见 `tests/main_thread_dispatch_test.cpp`）；直接调用 `show_about_window()` 仍是 UI 亲和 API，非 UI 线程请改走 `commands().invoke("about.open", …)`。Windows 真机复用档状态见 `docs/capability-matrix.md` §3.8。
- 更新状态：`update_status` 由应用桥接现有 updater 的最近一次检查结果；框架只展示，不改变渠道、强制或验签语义。
- 诊断复制：`about_diagnostics_text` 包含框架字段、`extra_fields`、链接与动作标识（id/命令），只读数据、不执行动作，复制结果自包含。
- 品牌与诊断路径属于应用配置：`app_version` / `build_number` / `diagnostics_path` 为空时页面如实显示「未提供」「未配置」。

### 全局快捷键（`fns/kernel/hotkey.h`，内置命令 `hotkey.*`）

应用级全局热键注册（#8 WP1）：组合文本解析、Runtime 注册表、命中派发与三后端原生实现。

- C++ 入口：`Runtime::hotkey_supported()`、`register_hotkey(id, combo, on_hit)`、`unregister_hotkey(id)`、`hotkeys()`（`[{id, 规范化 combo}]` 快照）。**UI 亲和**：注册表只在平台 UI 线程读写，非 UI 线程直调返回 `WrongThread`（detail 给出改法），Worker 场景改走内置命令或自行 `platform().post`。`on_hit` 在 UI 线程恰触发一次；`unregister_hotkey` 返回后该 id 不再触发；重复 id＝替换（先卸后装）；Runtime 析构前全量注销。
- 内置命令（均 `exec_on = Main`，capability 与命令同名，默认拒绝、应用显式 allow）：

| 命令 | payload | 返回 |
| ---- | ---- | ---- |
| `hotkey.register` | `{"id":"show_main","combo":"Ctrl+Alt+M"}` | `"true"`；失败带三要素 detail |
| `hotkey.unregister` | `{"id":"show_main"}` | `"true"`；未注册回 `"false"`（幂等，不报错） |
| `hotkey.list` | `{}` | `[{"id":"..","combo":".."}]`（combo 为规范化文本） |

- 命中事件：`hotkey.pressed`，payload `{"id":"..","combo":".."}`（EventBus + IPC 回传，UI 线程派发，裁决点 A②）。
- 组合语法（大小写不敏感，`+` 分隔，token 两侧允许空白）：修饰键 `Ctrl / Alt / Shift / Super`（`Win`/`Cmd` 为 Super 别名）至少一个；主键恰好一个——单个字母/数字、`F1..F24`、`Space / Enter / Tab / Esc / Left / Right / Up / Down`（`Return`、`Escape`、`Arrow*` 为别名）。裸键（无修饰键）直接判 `InvalidArgument`。`parse_hotkey_combo` / `format_hotkey_combo` 满足 `parse(format(c)) == c`（修饰键按 Ctrl→Alt→Shift→Super 定序）；表驱动用例 `tests/hotkey_combo_test.cpp`。
- 平台语义与边界（如实分档，总览见 `docs/capability-matrix.md` §3.12）：
  - **Windows**：message-only 宿主窗口 + `RegisterHotKey`；被其他进程占用回 `Conflict`（`ERROR_HOTKEY_ALREADY_REGISTERED`）；系统 auto-repeat 直透（重复触发即重复回调）。
  - **macOS**：会话级 `CGEventTap` **旁路监听**（不吞键）。注册前提是辅助功能/输入监控权限：未授权回 `Forbidden`（detail 指授权路径），绝不假成功。**已知差异**：旁路监听探测不到其他进程的同组合，多应用注册同一组合会同时触发，与 Win/X11 抓取式语义不同；跨进程「被占」在 mac 上不构成错误。tap 回调现场禁止阻塞（超时会遭系统自动禁用，实现已自动重挂）；autorepeat 在回调内过滤，重复不触发；`F21..F24` 无标准键码回 `NotSupported`。
  - **Linux/X11**：root 窗 `XGrabKey`，每组合抓 4 个修饰键变体（裸/Lock/Mod2/Lock+Mod2）屏蔽大小写与数字键盘态差异；任一 `BadAccess` 整组回滚并回 `Conflict`，不半注册；KeyPress 未见 KeyRelease 即判 auto-repeat 去抖。**Wayland 会话不做**：`hotkey_supported()` 为 false、注册回 `NotSupported`（XWayland 抓取语义不完整，宁可不提供也不假支持）。
- 冲突文案三要素（发生了什么 + 具体值 + 改哪里）：本进程内同 combo 被其他 id 占用 → `Conflict` 指占用者 id；后端注册失败 → 按后端语义给建议（换组合/释放占用/授权路径）。Ctrl+Alt+F1..F6 等系统保留组合由占用方语义决定，报错口径同上。

### 开机自启（内置命令 `app.autostart_*`）

开机自启开关（#8 WP2）：Runtime 守卫＋应用标识解析＋`app.autostart_set|get` 命令面与三后端系统登记。

- C++ 入口：`Runtime::autostart_supported()`、`set_autostart(enable, extra_args = {})`、`autostart_enabled()`（`std::optional<bool>`）。**UI 线程收口**：`set` 非 UI 线程回 `WrongThread`（detail 给出改法），`autostart_enabled()` 非 UI 线程答 `nullopt` 并记 `autostart.wrong_thread` 日志——绝不跨线程摸系统状态、绝不伪造。后端「答不上来」（能力未实现、标识未注入、读取异常）一律 `nullopt`／NotSupported 错误，**绝不用 `false` 伪装「已关闭」**。
- 应用标识：`Runtime::initialize` 经 `Platform::configure_autostart(app_id)` 一次性注入，解析口径与 WebView2 用户数据目录同源（`RuntimeConfig.app_id` 优先，空回退 `crash_app_id`；皆空则 `set` 判 `InvalidArgument`）。Win＝HKCU Run 值名；Linux＝autostart 桌面项文件名；macOS＝`SMAppService.mainApp` 以 bundle 身份定位，无需注入（`configure_autostart` 默认空实现）。
- 内置命令（均 `exec_on = Main`，capability 与命令同名，默认拒绝、应用显式 allow）：

| 命令 | payload | 返回 |
| ---- | ---- | ---- |
| `app.autostart_set` | `{"enable":true,"args":"--minimized"}`（args 可选字符串） | `"true"`；失败带三要素 detail |
| `app.autostart_get` | `{}` | `{"enabled":true|false}`；后端无法作答回 `NotSupported` 错误，不伪 false |

- 真状态回读契约：`autostart_enabled()` / `app.autostart_get` 每次落到系统真值（注册表/登录项/桌面文件），**无进程内缓存**——用户手动删除登录项、GPO/MDM 清杀后查询必须如实翻转（契约测试 `tests/autostart_test.cpp` 以「每次查询必达后端」为变异必红锚点）。`set` 幂等：`enable=true` 一律覆盖写（含 args 变更），`enable=false` 删除、对不存在的项视为成功（卸载零残余）。
- 平台语义与边界（如实分档，总览见 `docs/capability-matrix.md` §3.13）：
  - **Windows**：`HKCU\Software\Microsoft\Windows\CurrentVersion\Run`，值数据 `"<exe 全路径>" <args>`（exe 加引号，args 原样附加）；回读按大小写不敏感路径比对——值指向其他 exe（同名应用换装/搬移）如实报 `false`，不改写不隐瞒。HKCU 在所有桌面会话可用、无前置权限；企业策略登录后清杀属「set 成功 ≠ 拉起」契约。
  - **macOS**：`SMAppService.mainApp` 登录项，仅 macOS 13+（12 及以下 `NotSupported`，无 SMLoginItem/LaunchAgent legacy 回落）。**`extra_args` 被忽略**——SMAppService 对主应用无带参拉起能力，如实分档不假装有参数。状态映射：`Enabled`→true；`RequiresApproval`→true（已登记、待用户在「系统设置→登录项」批准，能否拉起以批准为准）；`NotRegistered`/`NotFound`→false；`unregister` 未注册项（POSIX `ENOENT`）视为幂等成功。
  - **Linux/X11**：XDG autostart 桌面项 `$XDG_CONFIG_HOME/autostart/<app_id>.desktop`（回退 `$HOME/.config`），临时文件＋rename 原子替换不留半写；`Exec`＝本 exe 绝对路径（含空白按规范加引号）＋原样 args。`app_id` 过路径安全闸（空/超长/`..`/分隔符/控制字符拒绝）。回读＝文件存在且 `Exec` 首 token 指向当前 `/proc/self/exe`。**Wayland 会话不做**：口径＝X11 桌面会话；非桌面环境（无 HOME/XDG_CONFIG_HOME）`set` 回 Failed、`enabled` 答 nullopt。
- 错误文案三要素（发生了什么 + 具体值 + 改哪里）：`Forbidden` 指 GPO/MDM 排查与安装器代写路径；`InvalidArgument` 指 `[app].identifier` 配置位；`NotSupported` 指受支持桌面会话清单。日志键：`app.autostart_set`（成功记录 enable/app_id）。

### 窗口状态持久化（`fns/kernel/window_state.h`，内置命令 `window.get_state` / `window.apply_state`）

窗口几何持久化（#8 WP3，裁决 C＝框架自带读写、路径由应用给）：装配期恢复、关窗/退出快照与内置命令面。设计契约见 [catchup-window-system.md](catchup-window-system.md) §3.3。

- 配置：`RuntimeConfig.window_state_file`（建议 userData 目录下，如 `%APPDATA%\<app-id>\window_state.json`）。**空＝关闭该特性**：不恢复、不快照、命令仍可显式读写几何。`restore_on_start`（默认 true）关闭时仍积累快照，应用可择机经 `window.apply_state` 自行恢复。
- 文件形状＝框架私有 JSON（应用不解析）：复用 `StateStore` 原子写（临时文件＋rename），键 `"window.<index>"`，值＝单条 `WindowState` 序列化串。`WindowState`：`{x, y, width, height, maximized, version}`——**物理像素**、`width/height` 为客户区（#18 §4 口径）、`x/y` 为外框左上角、主屏原点锚定（不做副屏 id 匹配）。
- 损坏容错（绝不半应用）：`version` 不符 / 任一记录解析失败 / 文件整体非法＝**整体回落默认**（一条都不应用）＋ `window.state_corrupted` 日志（reason 区分 store_load_failed / entry_invalid）。首启无文件静默。
- 恢复时序：`initialize` 内、首个 `add_window` 之前读文件；装配期逐窗在 `create_window` 之后 apply（先 clamp 再 Move/Resize）。成功时发布 `window.state_restored`，payload `{"index":N,"clamped":bool}`——此刻页面尚未加载，事件只达 EventBus/既有桥，如实不回补。
- 快照时序：`close_window` 瞬间记入关窗表并落盘（原生窗口销毁后读不回几何）；`run()` 收尾全量重写（未关窗读当前几何、已关窗用关窗瞬间记录）。非 UI 线程触发持久化＝跳过并记 `window.state_persist_skipped`（几何读写收口 UI 线程，三后端原生查询线程约束）。
- clamp 判据（`clamp_window_state` 纯函数，三端共用一段）：恢复矩形与任一 monitor **work area**（`MonitorInfo.work_*`，后端答不上时回落全屏几何）交集高度 ≥ 64px（标题栏可抓条）→ 保留；否则平移主屏 work area 中央，`maximized` 标志保留。`MonitorInfo` 扩展了 `work_x/work_y/work_width/work_height`（Win=`GetMonitorInfo.rcWork`、mac=`visibleFrame`、X11=`_NET_WORKAREA` 缺失保持 0 回落全屏）。
- 内置命令（均 `exec_on = Main`，capability 与命令同名，默认拒绝、应用显式 allow）：

| 命令 | payload | 返回 |
| ---- | ---- | ---- |
| `window.get_state` | `{"index":N}` 可省（缺省取调用窗口上下文） | `WindowState` JSON（实时几何，非快照） |
| `window.apply_state` | 完整 `WindowState` JSON＋可选 `"index":N` | `{"applied":bool,"clamped":bool}`；非法 payload / version 不符回 `InvalidArgument`（不静默吞） |

- 表驱动用例 `tests/window_state_serialize_test.cpp`（clamp 边界/serialize 往返）＋ `tests/window_state_test.cpp`（FakePlatform 时序/损坏整体回落/命令面）。

### 无边框窗口与透明（内置命令 `window.set_drag_regions` / `start_drag` / `maximize` / `unmaximize`）

无边框＋拖拽区＋透明（#8 WP4，裁决 D②＝显式 API，不做 CSS `-webkit-app-region` 兼容层；CSS 拖拽随 #14）。设计契约见 [catchup-window-system.md](catchup-window-system.md) §3.4，平台分档见 `docs/capability-matrix.md` §3.15。

- 建窗：`WindowOptions.frameless` / `transparent`（默认 false＝今日行为逐字节不变）。Win＝`WS_POPUP` 基座按需保留 `WS_THICKFRAME`＋DWM 在位才 `WS_EX_LAYERED`（alpha 255 基座，WebView2 背景改全透）；mac＝**「透明标题栏＋全尺寸内容」形态**（Tauri 同款，保 Cmd+W/菜单键路由——偏离 §3.4 字面 borderless，如实档）；X11＝`gtk_window_set_decorated(FALSE)`＋RGBA visual（无合成器不透明回落）。
- 拖拽区（客户区物理像素，左上原点）：C++ `Window::set_drag_regions(std::vector<Rect>)` 替换语义；命中判据＝`hit_test_frameless` 纯函数（外圈缩放条恒优先于拖拽区；表序首个包含矩形＝Drag；空表＝全客户区不可拖；区内按钮由前端**拆洞提交**——探针落洞即客户区）。
- **px × devicePixelRatio 换算**：前端 `getBoundingClientRect()` 给 CSS 像素，须乘 `window.devicePixelRatio` 并取整后提交（物理像素契约）。示例：
  ```js
  const r = el.getBoundingClientRect();
  const d = window.devicePixelRatio;
  await invoke("window.set_drag_regions", [{
    x: Math.round(r.left * d), y: Math.round(r.top * d),
    width: Math.round(r.width * d), height: Math.round(r.height * d),
  }]);
  ```
- WebView 吞掉的指针事件到不了原生窗口/事件流——前端在可拖元素的 `mousedown` 上调 `window.start_drag` 兜底（Win=`SC_MOVE` 模态环；mac=`performWindowDragWithEvent`；X11=`begin_move_drag`）。
- 内置命令（均 `exec_on = Main`，capability 与命令同名，默认拒绝）：

| 命令 | payload | 返回 |
| ---- | ---- | ---- |
| `window.set_drag_regions` | `[{x,y,width,height},…]` 或 `{"regions":[…]}` | `"true"`；任一元素非法/超 64 条＝整体拒绝 `InvalidArgument`（不半应用） |
| `window.start_drag` | `{"index":N}` 可省 | `"true"`；后端不支持回带三要素 detail |
| `window.maximize` / `window.unmaximize` | `{"index":N}` 可省 | `"true"`；`unmaximize` 幂等（未最大化即成功） |

- 表驱动用例 `tests/window_frameless_test.cpp`（21 例命中表＋解析快照不变＋命令面；超限截断变异必红锚）。

### 帧协议（`fns/ipc/frame.h`、`frame_codec.h`、`base64.h`）

- 20 字节定长头：magic `"FNS1"`、version 1、type、flags、id、method 长度、payload 长度，全部小端。
- 帧类型：`Invoke / Response / Event / Error / Cancel / Hello`；标志：`kCompressed / kBinary / kOneWay / kChunked`。
- 单帧上限 64 MiB。
- `encode(std::span<std::byte>, const FrameView&)`、`decode(std::span<const std::byte>)` 不持有输入，返回视图引用调用方缓冲区。
- 错误码：`BufferTooSmall / BadMagic / UnsupportedVersion / InvalidType / FrameTooLarge / Truncated`。
- WebView 文本通道以标准 Base64 承载二进制帧：`base64_encode / base64_decode`。

### 前端客户端（`fns/frontend/ipc_client.h`）

注入 `kIpcClientJs` 后页面获得 `window.__fns.invoke(method, payload, options)` 与 `window.__fns.onEvent(handler)`；帧构造与解析均在 JS 侧完成。请求的对象 payload 会由客户端 `JSON.stringify`，字符串 payload 原样发送；事件回调的 `payload` 同样是原始文本。

**`invoke` 层不做自动 JSON 解析，生成绑定层做。** `window.__fns.invoke` 与 npm client 的 `invoke` 始终把原始帧文本 resolve 出来：`std::string` 返回值是 `Value::to_json()` 去引号后的普通文本；其余生成命令的返回值（数字、布尔、64 位带引号串、struct）到达的是 JSON 文本。`fns gen bindings` 产出的绑定已对非 string 返回值自动 `.then((text) => JSON.parse(text) as T)`（判定与口径见[命令序列化设计](cmdgen-serialization.md)），绕过绑定直接用 `window.__fns.invoke` 则仍需自行转换；直接注册的原生 `CommandHandler` 原样返回其 `CommandResult::value`，框架不会再去引号或序列化。因此对 `invoke` 而言即使 TypeScript 声明为 `Promise<number>`，运行时首先得到的仍是 `string`，泛型只是编译期声明。需要类型化值时由调用方按自己的返回编码显式转换：

```ts
const reply = await window.__fns.invoke("greet", { name: "Fenestra" }); // 已是普通文本
const count = Number(await window.__fns.invoke("count"));                // "3" -> 3
const enabled = JSON.parse(await window.__fns.invoke("is_enabled"));      // "true" -> true
// fs.stat 需已注册、授权，且 path 位于 FsOptions::roots 内。
const info = JSON.parse(await window.__fns.invoke("fs.stat", { path }));   // JSON 文本 -> 对象
```

不要对 `greet` 这类普通字符串再调用 `JSON.parse`；它没有外层引号。走 `fns gen bindings` 生成的绑定时这层转换已自动完成：非 string 返回值的绑定直接给出解析后的类型化结果。

`options.signal` 接受标准 `AbortSignal`：中止时 Promise 以 `AbortError` 拒绝，同时发送 `Cancel` 帧让内核丢弃结果。所有错误对象都带 `code`：`cancelled` 映射为 `AbortError`，`timed_out` 映射为 `TimeoutError`，`invalid_argument` / `not_found` / `forbidden` / `not_supported` / `wrong_thread` / `conflict` / `failed` / `bad_request` 为带 `code` 的普通 `Error`。错误信封中的 `detail` 非空时用作异常消息；不要依赖它做程序分支。`fns gen bindings` 产出的每个函数都把 `signal?: AbortSignal` 作为末位参数透传给 `invoke`（`invoke<T>(name, payload, { signal })`）。

```js
const controller = new AbortController();
const pending = window.__fns.invoke("report.export", { format: "pdf" }, { signal: controller.signal });
controller.abort(); // Promise 以 AbortError 拒绝；内核标记 Cancelled
```

## 6. 资源与安全

### AssetProvider（`fns/kernel/asset.h`）

```cpp
class AssetProvider { virtual std::optional<std::string> load(std::string_view path) const = 0; };

std::optional<std::string> asset_path_from_url(std::string_view url); // app:// → 逻辑路径
std::string_view mime_type_for(std::string_view path);
std::unique_ptr<AssetProvider> make_directory_asset_provider(std::filesystem::path root);
std::unique_ptr<AssetProvider> make_memory_asset_provider(std::map<std::string, std::string>);
```

目录提供者拒绝绝对路径与 `..` 逃逸；`app://` 解析会做百分号解码并拒绝反斜杠与越界。目录式 URL（以 `/` 结尾）映射到目录下的 `index.html`，精确路径未命中时提供者也会回退尝试 `<path>/index.html`；`mime_type_for` 对目录式或无扩展名路径返回 `text/html`。

### 内嵌资源（`fns/kernel/asset_bundle.h`）

```cpp
enum class AssetCompression : std::uint8_t { None = 0, Zstd = 1 };
struct AssetEntry { std::string_view logical_path; const std::uint8_t* data; std::size_t stored_size, original_size; AssetCompression compression; };

bool zstd_available() noexcept;
std::unique_ptr<AssetProvider> make_asset_bundle(std::vector<AssetEntry> entries);
```

清单非法（路径越界、尺寸不一致、重复路径等）时返回 `nullptr`；构建期未链接 zstd 时，Zstd 条目加载返回空而不是错误数据。生成代码由 `fns embed` 产出。

### CSP（`fns/kernel/csp.h`）

`kDefaultCsp` 只允许同源脚本与资源；`kDevLoopbackCsp` 在此基础上仅放行 `127.0.0.1` / `localhost` 的模块与 WebSocket，供 Vite HMR 使用。`is_loopback_dev_url` 仅接受 http/https 且主机为上述两者（拒绝 `0.0.0.0`、局域网地址与其他域名）；`select_content_security_policy(strict_policy, dev_mode, page_url)` 决定最终策略：开发态回环地址才放宽，严格模式与生产路径始终返回严格策略。`inject_csp_meta` 在首个 `<head>` 后注入 meta；`make_csp_asset_provider` 对 HTML 资源统一包装。

### 能力策略（`fns/kernel/security.h`）

```cpp
void allow(std::string_view capability);
void deny(std::string_view capability);
bool is_allowed(std::string_view capability) const;
void set_default(bool allowed);   // 初始 false（默认拒绝）
```

`deny` 优先于 `allow`；命令的 `capability` 字段参与校验。

## 7. 事件、日志与可观测性

- `EventBus`（`event.h`）：`subscribe(topic, handler)` 返回非零 `SubscriptionId`，`unsubscribe`、`publish`；发布时复制处理器列表，回调内可安全退订。
- `Metrics`（`metrics.h`）：计数器与 gauge 线程安全，`snapshot_json()` 输出 `{"counters":{...},"gauges":{...}}`；`metrics()` 返回进程级默认实例。
- 日志（`log.h`）：`LogLevel`、`LogRecord`、`set_log_sink`、`set_log_level`、`log_info/log_warn/log_error`；`format_log_record` 生成单行 JSON。`install_file_log_sink(path, max_bytes, max_files)` 安装滚动文件出口（JSON Lines，按大小轮转）。
- 崩溃（`crash.h`）：`CrashReport`、`format_crash_report`、`install_crash_handler(app_id, dump_dir)`、`uninstall_crash_handler()`；`set_crash_context` / `set_crash_window` / `record_recent_command` 由 Runtime 填充版本、平台、当前窗口与最近命令。报告写到 `crash-<app_id>-<pid>.json`（同一进程多次进入处理器时追加，不覆盖），Windows 额外生成同名 `.dmp` minidump。报告包含应用标识、版本、平台、当前窗口、时间、异常/信号码、最近 16 条 IPC 命令与可用的堆栈帧地址（Windows minidump 可还原符号栈）。处理器捕获宿主进程的未处理异常与致命信号，不做渲染进程隔离；渲染侧崩溃走 `webview.crashed`。
- 重启读取：`read_last_crash(dump_dir, app_id)` 返回最新的 `crash-<app_id>-*.json`；Runtime 在 `initialize` 时读取并通过 `last_crash()` 暴露，同时发布 `crash.recovered` 事件（payload 为原始 JSON）。该事件在 `initialize` 期间发布，需要在启动时处理的订阅者应在调用 `initialize` 之前订阅 `events()`。`crash_dump_dir` 为空时只写 stderr，不会读取或发布恢复事件；`crash_app_id` 为空会禁用处理器，`crash_app_version` 为空回退 `kVersionString`。
- 内核事件主题：`webview.crashed`（窗口索引）、`crash.recovered`（原始 JSON）、`instance.forwarded`（参数 JSON 数组）、`deep_link.opened`（原始 URL）、`file.opened`（路径 JSON 数组）、`window.close_requested`（`{"index":N}`）、`window.closed`（`{"index":N}`，窗口真实关闭）、`app.quit_requested`（`{}`）、`app.session_end`（`{"phase","reason","source","cancelable","critical","proceeding"}`）、`accessibility.changed`（偏好 JSON）、`menu.command`（命令 id）、`hotkey.pressed`（`{"id","combo"}`，UI 线程派发，见 §5「全局快捷键」）。

## 8. 配置、状态与国际化

- `parse_app_config`（`config.h`）/ `load_app_config`（`config_binding.h`）：解析 `Fenestra.toml` 子集，返回 `AppConfig`。错误为带行号的 `ConfigError`（`kind + line + message`，`to_string()` 输出 `line N: ...`）。
- `apply_runtime_options`（`config_binding.h`）：把声明的 window/security/instance/crash/runtime，以及 `[app].identifier`、`[webview].user_data_dir` 应用到 `RuntimeConfig`（entry 拼接为 `app://localhost/<entry>`；未声明的字符串字段保留默认值）。**它不负责应用 `[permissions]`、`[about]`、`quit_guard` / `exit_on_last_window_closed`、`[update]`、`[plugins]` 或 `[host]`**：当前配置结构没有 `[about]` 和退出守卫字段，其余已解析配置也需要应用代码分别接线。尤其不要误以为写了 `[plugins]` 就会自动启动宿主。
- `apply_permission_options`（`config_binding.h`）：把 `[permissions]` 应用到 `CapabilityPolicy`——`default_allow` 设定默认，随后 allow 列表、deny 列表依次写入（deny 在后，同名 deny 覆盖 allow）。解析阶段即校验能力名（只允许字母、数字、`.`、`_`、`-`），非法名带行号报 `invalid_argument`，拼写错误不会静默失效。与 `apply_runtime_options` 一样需要应用代码显式调用，框架不会自动接线。

当前解析器接受的完整配置示例如下（**可解析不等于会自动应用**，边界见上一条）：

```toml
[app]
name = "Demo"
version = "2.1.0"
identifier = "com.example.demo"

[window]
title = "Demo App"
width = 1024
height = 720
resizable = false

[build]
frontend_dir = "web"
entry = "index.html"
dev_reload = true

[security]
csp = "default-src 'self'; connect-src 'self'"
allowed_connect_origins = "https://api.example.com, https://cdn.example.com:8443"

[permissions]
default_allow = false
allow = "app.greet, fs.read, shell.execute, http.fetch"
deny = "fs.write"

[shell]
max_output_bytes = 262144        # 默认 256 KiB（stdout/stderr 各自上限）
timeout_ms = 30000               # 默认 30 s，payload 可覆盖（上限 10 min）
[[shell.allowed]]
name = "git"
path = "git"
resolve = "path"                 # 裸命令名必须显式 path（默认 fixed＝按 path 原样定位）
args = ["log", "-1", "--format=%h"]
[[shell.allowed]]
name = "foo-cli"
path = "$APPDIR/bin/foo-cli"     # sidecar：捆绑资源，$APPDIR 注册期展开为应用目录
args = ["--json", "{0}"]         # {n} 占位段接受任意单个 argv token

[http]
allowed_hosts = ["https://api.example.com:8443"]  # 精确 origin，逐跳重定向也过此表
max_response_bytes = 2097152     # 默认 2 MiB，超限截断置 truncated

[package]
name = "demo"
vendor = "Example"
icon = "assets/icon.png"
formats = "zip, tgz, deb"        # 也接受 TOML 数组：formats = ["zip", "deb"]
appimage = true
[[package.resources]]
src = "tools/foo-cli"            # 相对项目根（禁绝对路径/盘符/`..` 段）
dest = "bin/foo-cli"             # 相对应用目录（同守卫；POSIX 自动置可执行位）

[update]
enabled = true
endpoint = "https://updates.example.com/manifest.json"
channel = "stable"
public_key = "ed25519:..."

[plugins]
enabled = true
host = "bin/fns_plugin_host"       # 留空则在应用同目录查找
max_restarts = 1
startup_timeout_ms = 5000
command_timeout_ms = 30000
serial = false
signature_policy = "require"       # require | allow-unsigned
public_key = "ed25519:<64 位十六进制>"

[host]
log_path = "logs/plugin-host.log"  # 留空仅写 stderr
max_memory_mb = 256                # 0 表示不限制
max_cpu_seconds = 30               # 0 表示不限制
heartbeat_ms = 5000                # 0 表示关闭探活

[instance]
single_instance_id = "com.example.demo"  # 空则禁用单实例
deep_link_scheme = "demo"
activate_on_forward = true

[crash]
enabled = true
dump_dir = "dumps"                 # 留空只写 stderr
app_id = "fenestra"
app_version = "1.0.0"              # 留空回落到 [app].version

[runtime]
strict_csp = false                 # 强制生产 CSP（同 FNS_STRICT_CSP=1）
dev_metrics_panel = false          # 开发态指标浮层
webview_auto_restart = true
webview_max_restarts = 3
ipc_workers = 0                    # 0 = 按硬件并发度取 2..8
forward_accessibility_preferences = true

[webview]
user_data_dir = ""                # 空 = Windows 按 app-id 派生；其他平台当前不使用该覆盖
```

校验规则：

- 未知 `[section]`、已知 section 中的未知键、顶层键值、缺少 `=` 与未闭合 section 都直接报错，并给出 1 起的行号；
- `window.width/height` 必须是正整数；布尔字段只接受 `true/false/on/off/1/0`；
- `security.allowed_connect_origins` 逐项走 `normalize_connect_origin`，拒绝路径、凭据、通配符与非法端口；
- `package.formats` 只允许 `zip/tgz/deb/dmg/msi/appimage`；
- `update.enabled = true` 时必须提供 `http(s)` 的 `endpoint`，`channel` 只允许 `stable/beta`；
- `plugins.signature_policy` 只允许 `require/allow-unsigned`；`public_key` 必须是 64 位十六进制（可带 `ed25519:` 前缀），显式声明 `[plugins]` 且 `enabled = true` 时 `require` 策略必须同时给出公钥；
- `plugins.max_restarts` / `host.max_memory_mb` / `host.max_cpu_seconds` / `host.heartbeat_ms` 为非负整数，`startup_timeout_ms` / `command_timeout_ms` 为正整数；
- `identifier` 只允许字母、数字、`.`、`_`、`-`；
- `shell.max_output_bytes` / `shell.timeout_ms` 为正整数；`[[shell.allowed]]` 每条必须有 `name`（字母、数字、`.`、`_`、`-`）与 `path`，`resolve` 只接受 `fixed`/`path`，`args` 数组须闭合，占位段必须写成 `{非负整数}`；
- `[http] allowed_hosts` 逐项须为 `http(s)://host[:port]` 精确 origin（拒绝路径、查询、凭据、通配符与非法端口），`max_response_bytes` 为正整数；
- `[[package.resources]]` 每条必须有 `src`，且 `src` 带出时 `dest` 必填；两者都须为相对路径（拒绝绝对路径、盘符、UNC 与 `..` 段，`src` 越出项目根/`dest` 越出应用目录都是注入面），条目间 `dest` 不得重复；
- 列表键（`permissions.allow/deny`、`security.allowed_connect_origins`、`package.formats`、`[[shell.allowed]].args`、`[http].allowed_hosts`）统一接受逗号分隔串（裸串或整体引号包裹的旧形态）与 TOML 数组两种写法；数组形态按引号感知拆分，带引号项内的逗号原样保留在项中。
- `StateStore`（`state.h`）：JSON 键值状态，`load / save / get / set / erase / size / path`；保存写临时文件后原子替换。
- `Translator`（`i18n.h`）：`add_messages`、`load_file(locale, key=value 文件)`、`set_locale`、`set_fallback`、`tr(key)`；查找顺序为当前语言 → 回退语言 → key。

## 9. 系统集成

| 头文件 | 关键 API |
| ---- | ---- |
| `system.h` | `platform_name()`、`system_snapshot()`、`list_monitors()`、`parse_deep_link(url, scheme)`、`SystemWatcher` |
| `tray.h` | `TrayIcon`：`supported / show / hide / visible / set_tooltip / set_menu / on_activate / on_command` |
| `menu.h` | `MenuItem`、`MenuBuilder`、`validate_menu`、`find_menu_item`、`count_menu_commands`；命令 id 在整棵树内唯一；`StandardEditCommand` 与 `MenuBuilder::standard(...)` 生成走原生编辑通道的标准项（id 为 `standard.*`，不发布 `menu.command`） |
| `clipboard.h` | `make_cf_html(html, source_url = {})`、`parse_cf_html(data)`：Windows `HTML Format`（CF_HTML）载荷的构造与片段解析，偏移按 UTF-8 字节计算 |
| `notification.h` | `Notification{title, body, silent}`、`valid_notification` |
| `diagnostic.h` | `Diagnostic::forbidden(capability)` / `navigation_intercepted(url, reason)` / `csp_violation(url, directive)` / `asset_miss(path)`：统一 detail 文案（三要素：现象 + 值 + 修复字段）；`log_event(event, url, reason, hint)` 输出 `{url, reason, hint}` 结构化日志，事件名 `navigation.intercepted` / `csp.violated` / `asset.miss`；`report(sink, ...)` 在落日志的同时把同一事件经 sink 转发给前端（`WebView::on_diagnostic` 注册，载荷 `{url, reason, hint?}`，是否展示由应用层决定）；`csp.violated` 在 WebView2 / WKWebView 经文档创建时注入的 `securitypolicyviolation` 监听上报（`reason=blocked_by_policy`）；WebKitGTK < 2.44 经渲染进程 console 消息可观测（`reason=renderer_console`，2.44 起该 API 被移除，留空不伪造） |
| `dialog.h` | `FileDialogOptions{title, default_path, filters, multi_select, directory, save, default_extension}`、`FileDialogResult{confirmed, paths}`、`valid_file_dialog_options`；弹出经 `Runtime::show_file_dialog` |
| `secret_store.h` | `Secret{service, account, secret}`、`validate_secret`；读写经 `Runtime` / `Platform` |
| `single_instance.h` | `SingleInstance(app_id)`：`acquire()` → `Primary / Secondary / Failed / Disabled`，`is_primary()`、`listen(handler)`、`forward(args)`、`release()`（让位：停监听 + 放锁，幂等，§13.1） |
| `file_association.h` | `validate_file_association`、`plan_file_association`、`register/unregister_file_association(..., dry_run = true)` |
| `hotkey.h` | `HotkeyModifier`、`HotkeyKey`、`HotkeyCombo`、`parse_hotkey_combo`、`format_hotkey_combo`、`hotkey_key_name`、`hotkey_modifier_name`：全局快捷键组合文本的纯函数解析/归一（语法与平台边界见 §5「全局快捷键」，能力状态见 `capability-matrix.md` §3.12） |
| `protocol_registration.h` | `validate_protocol_registration`、`plan_protocol_registration`、`register/unregister_protocol(..., dry_run = true)`；默认 dry-run，macOS 注册需安装包 Info.plist |
| `system.h` | 另含 `deep_link_from_arguments(args, scheme)`：从命令行提取深链接 URL（Windows/Linux 协议启动方式） |
| `accessibility.h` | `AccessibleRole`、`AccessibilitySupport`、`AccessibilityPreferences`、`accessibility_preferences_json`、`accessible_name_script`、`tab_cycle_script`、`accessibility_bootstrap_script` |
| `plugin.h` | `kPluginAbiVersion`、`PluginHost`、`PluginEntry`、`Plugin::open/attach`；稳定 C ABI，`FNS_PLUGIN_EXPORT` |
| `plugin_host.h` | `PluginHostOptions`（签名、`PluginHostLimits`、日志与心跳）、`PluginHostProcess::launch/attach/detach/alive/healthy/degraded/kill`；独立进程宿主客户端（详见 [plugin-host.md](plugin-host.md)） |
| `plugin_protocol.h` | `kPluginHostProtocolVersion`、握手/加载报文编解码、`PluginCommandInfo`；主进程与 `fns_plugin_host` 之间的线协议 |
| `plugin_signature.h` | `PluginSignaturePolicy`（`AllowUnsigned`/`Require`）、`PluginSignatureOptions`、`verify_plugin_signature`；对插件字节做 Ed25519 验签，签名文件为 `<plugin>.sig` |
| `database.h` | 可选 SQLite：`Database::available/open`、`execute`、`query`、`last_insert_row_id` |

剪贴板（纯文本 / HTML / PNG 图片）与钥匙串不支持的平台返回 `false` / `nullopt`；`Platform::post` 是把工作线程结果切回 UI 线程的唯一推荐方式。

文件对话框路径编码：`FileDialogOptions::default_path` 是 `std::filesystem::path`；Windows 上预填文件名与父目录直接使用 `native()` 宽字符，不做 `path::string()` 往返；`valid_file_dialog_options` 在 `noexcept` 中按原生字符检查，避免不可表示字符触发 `terminate`。完整说明见 [上手教程 · Windows 中文路径](getting-started.md#windows-chinese-path) 与 [故障排查 · Windows 中文路径](troubleshooting.md#windows-chinese-path)。

插件约束（`plugin.h`）：

- `register_command` 要求名称、**非空 capability** 与处理器齐全；空 capability 直接拒绝并使 `attach` 失败，不再有“空能力即公开命令”的漏洞；
- 注册为 `ExecOn::Worker`，`Plugin::AttachOptions::command_timeout_ms` 控制超时；超时由 `CommandExecutor` 标记 `TimedOut`、丢弃晚到结果并释放串行许可；
- `Plugin::detach()` 摘除该插件登记的全部命令；析构函数先 detach 再 `FreeLibrary/dlclose`，避免注册表残留指向已卸载代码。首次注册失败会回滚同一次 attach 中已加入的命令。
- `Plugin::registered_commands()` 返回已注册命令的名称与 capability，供独立进程宿主回传主进程。

独立进程宿主（`plugin_host.h`）：

- `PluginHostProcess::launch()` 拉起 `fns_plugin_host`，完成 `hello/ready` 握手并发送 `host.load`；加载失败时返回 `nullptr` 并把宿主的错误文本写入 `error`。
- `attach()` 把插件命令注册为 `ExecOn::Worker` 代理，capability、超时与同名串行语义与同进程插件一致；重复 attach 或命令重名会回滚。`CommandRegistry` 必须比宿主对象活得久（或在销毁前调用 `detach()`），析构时依赖它摘除代理。
- 插件崩溃只会结束宿主进程：`alive()` 变为 `false`，挂起调用返回 `Status::Failed`，主进程继续运行；下一次代理调用会按 `PluginHostOptions::max_restarts` 重建宿主并重新加载插件。
- 连续重建次数用尽后 `degraded()` 为真，后续调用快速失败；`restart_count()` 返回累计重建次数，成功调用会清零连续崩溃计数。
- 宿主协议帧复用 `fns/ipc` 的 20 字节帧头，控制面 method 为 `host.hello`、`host.ready`、`host.load`；帧格式、序列化开销与三平台进程创建方式见 [plugin-host.md](plugin-host.md)。
- `default_plugin_host_path(app_executable)` 在应用可执行文件同目录查找 `fns_plugin_host(.exe)`；安装规则会把宿主与 `fns` CLI 一并放进 `bin`，便于随应用打包。

## 10. 命令运行时（`fns/command_runtime.h`）

供 `fns gen bindings` 生成物使用：

- `fns::Error{message}`：生成物 `std::expected<T, fns::Error>` 的错误类型；错误消息进入 Error 帧的 `detail`，错误码为 `failed`。若需要指定其他 `StatusCode` 或携带 detail，可直接注册返回 `CommandResult` 的命令并使用 `CommandError`。- `fns::Value`：JSON 参数载体，`parse / from / error / is_error / to_json / view`。
- `Value::View::require<T>(key)` 当前仅直接支持 `std::string / int / bool / double`，缺失或类型不符抛异常（由注册表转为 `failed`）；`at(key)` 返回嵌套视图。这里的 `int` 不是所有整数类型的统称，`int64_t`、`uint32_t`、`std::size_t`、`std::optional<T>`、`std::vector<T>`、`std::map<K,V>` 等没有通用 `require` 实现。
- 对生成器判定为结构体的参数，适配器调用 `Codec<T>::from(args.at("参数名"))`；`Codec<T>` 只有模板声明，应用必须为自己的结构体提供特化，否则生成文件能产出但不能编译。`from` 负责从 JSON 视图构造参数。生成期只校验结构体是否在同一头文件声明，无法检查特化是否存在，特化仍由应用编译期兜底。
- 返回值序列化口径（phase 2，详见[命令序列化设计](cmdgen-serialization.md)）：`std::string` / `std::string_view` 返回帧文本为解码后的原始字符串，绑定透传；**其余返回类型**帧文本一律 JSON，绑定出码 `.then((text) => JSON.parse(text) as T)`（判定基准是 C++ 返回类型——int64 组 TS 侧同为 `string` 但帧文本带引号，必须 parse）。64 位整型（`int64_t`/`uint64_t`/`long long`/`std::size_t`，即 `sizeof==8` 整型）经 `Value::from` 出**带引号 JSON 串**、TS 映射 `string`，全精度不丢；`bool`/32 位内整型/`float`/`double` 出裸 JSON 值。struct 返回值由生成器**聚合序列化**：cmdgen 按字段表在 `fns::gen::detail` 出 `to_value(const X&)`（依赖拓扑序、仅在有 struct 返回时生成），应用无需写任何 `Codec`。字段支持矩阵：窄标量、64 位组、`bool`、`float`/`double`、同头文件已声明 struct（可嵌套）、`vector<支持项>`、`optional<支持项>`（空出 `null`，TS 为 `T | null`）、`map/unordered_map<std::string, 支持项>`；矩阵外类型生成期报错。口径收紧：`long`/`unsigned long` 因平台宽度歧义**整体拒绝**（参数与返回都是）；参数侧复杂类型仍走 `Codec<T>::from`（见上条），64 位参数待 `require` 扩展另行排期。`void`、未声明 struct、顶层 `vector`/`optional` 返回仍拒绝。
- 生成器是词法/语法解析器，不是完整 C++ 编译器：函数声明需能被其识别，复杂宏、模板和重载不能按 libclang 的语义推断；`FNS_COMMAND_ARGS(...)` 的未知注解键现在生成期直接报错（附支持键列表），不再静默忽略。修改输入后应重新生成、编译并运行 `--check`。
- 上下文与交互式命令：把 `fns::kernel::CommandContext` 声明为**首位参数**时，cmdgen 不把它编入 payload、也不出现在 TS 绑定里，适配器注入 `fns::kernel::current_command_context()`（按值或 `const&` 声明皆可）；出现在非首位或声明多次都会生成期失败。`FNS_COMMAND_ARGS(interactive = true)` 生成 `CommandEntry::interactive`，注册时写入描述符，IPC 桥与插件宿主据此豁免该命令的超时截止；TS 函数照常接受末位 `signal?: AbortSignal`，用户取消经 Cancel 帧送达处理器的 `ctx.cancel`。
- `CommandEntry` 字段顺序与生成物初始化列表一致；`one_way` 当前由生成器固定写为 `false`，帧标志中的单向/分片/压缩/二进制位也尚未形成完整传输实现。

## 11. 自动更新（可选，`fns/updater/*`）

编译开关 `FENESTRA_ENABLE_UPDATER=ON`，依赖仓库内置 TweetNaCl（Ed25519）。

| 头文件 | 内容 |
| ---- | ---- |
| `version.h` | `Version{major, minor, patch}`、`parse_version`、`format` |
| `channel.h` | `ReleaseChannel{Stable, Beta}`、`parse_channel`、`channel_name`、`channel_accepts`（stable 只收 stable；beta 收两者） |
| `error.h` | `UpdateError` 与 `to_string`（含 `ChannelNotAllowed`、`ApplyUnsupported`） |
| `manifest.h` | `SignedEnvelope`（含可选 `key_id`）、`UpdateInfo`（统一版本/build/产物/可选字段）、`ManifestIdentity`、`ManifestProfile`（`supports` / `parse`）、`make_schema_v1_profile()`、`Manifest`（v1 兼容视图）、`parse_envelope`、`parse_manifest_identity`、`parse_manifest` |
| `signature.h` | `encode_hex`、`decode_hex`、`verify_ed25519`、`sign_ed25519` |
| `keyring.h` | `KeyPurpose{Manifest, Appcast}`、`SigningKey{key_id, purpose, public_key_hex}`、`Keyring`（按用途/key_id 选钥与验签）、`verify_envelope` |
| `state.h` | `UpdateState{last_seq, last_version}`、`ReleaseCursor{seq, version}`、`ReleaseStateStore`（`last_seen_seq` / `commit_seq`）、`make_file_release_state_store()`、`load_state`、`save_state` |
| `http.h` | `HttpClient` 抽象与 `make_system_http_client()`（Windows WinHTTP、macOS NSURLSession、Linux libcurl，构建期探测，缺失时降级为 `UnsupportedPlatform`） |
| `updater.h` | `UpdateConfig`（含 `channel`、可选 `keyring`、可选 `profile`、可选 `state_store`）、`UpdateInfo`、`Updater::check_now / download_now / download_async` |
| `apply.h` | `ApplyStrategy` 接口（`pre_apply` 否决 → `Cancelled`，§13.2）与 `make_green_tree_strategy / make_nsis_strategy / make_app_bundle_strategy / make_appimage_strategy`；`apply_update(package, strategy)`；已弃用的平台自动选择 `apply_update(package)` 与单参 `relaunch(exe)`（仅兼容旧调用方，CI 静态闸门 `scripts/check_deprecated_apply.py` 可传仓库根目录扫消费方）；`relaunch(exe, argv)`：POSIX `execv`、Windows `CreateProcessW` + `ExitProcess`，成功不返回（§13.1），调用前须先 `release_single_instance()` |

`check_now()` 顺序：拉取 → 验签 → 读取 `schema`/`product` 身份并认领 profile → profile 解析为 `UpdateInfo` → 渠道过滤（`ChannelNotAllowed`）→ 防重放与游标完整性检查（`ReplayDetected` / `CursorVersionMissing`）→ 防降级（`DowngradeRejected`）→ 提交 `release_seq`。验签在 `keyring` 非空时按信封 `key_id` 选择 `KeyPurpose::Manifest` 密钥，否则沿用单一 `public_key_hex`；appcast 签名用 `verify_envelope(keyring, KeyPurpose::Appcast, ...)` 独立校验。

清单 profile 只负责认领与解析：`ManifestProfile::supports(schema, product)` 决定是否认领，`parse()` 产出统一的 `UpdateInfo`。profile 不验签、不比较版本、不做渠道/灰度/强制判定；这些语义始终留在编排层，因此注入 v2 profile 仍复用同一套 `Keyring` 与多密钥隔离。`UpdateConfig::profile` 为空时使用内置 `SchemaV1Profile`；注入 profile 不认领时回退到内置 v1，内置也不认领则返回 `UnsupportedSchema`。

**调用顺序约束（有意为之，不是实现细节）**：profile 在验签之后被调用，签名信封不进入 profile；签名被篡改时 profile 不会被调用。不要为了省一次解码把解析提前到验签之前——这会让被篡改字段先进入解析器。

发布状态由 `ReleaseStateStore::last_seen_seq(product, channel)` / `commit_seq(product, channel, cursor)` 存取；store 不判断是否应推进，判重（序号回退、同序号换版本）留在 `Updater`。同序号只有「版本证据也一致」才允许幂等通过；store 若只返回 `seq`、不返回 `version`，检查仍 fail-closed，但返回独立的 `CursorVersionMissing`，其 `error_detail()` 明确提示需在 `commit_seq` 时持久化 `cursor.version`。只有同序号且 `version` 与清单不一致才返回 `ReplayDetected`。`UpdateConfig::state_store` 为空时使用 `make_file_release_state_store(state_file)`，保持既有单记录文件格式；需要多产品/多渠道隔离时注入自定义 store。

`download_now()` 校验大小与 SHA-256 后原子写入，不执行安装；清单 `size` 为 0（缺省）时跳过大小校验，哈希仍必须匹配。哈希与大小校验是 download/apply 编排的内部步骤，不作为可单独调用的公共 API；校验不能脱离编排单独使用（无法保证「先验签、后解析、再校验、原子落盘」的顺序）。`download_async()` 立即返回 `AsyncDownload{stop_source, future}`：后台线程流式读写并增量计算 SHA-256，`on_progress(downloaded, total)` 按块回调（8–64 KB，框架不节流；`total` 在 `size` 缺省时为 0），`on_complete(result)` 在整个任务结束时触发一次且位于最后一次进度之后；`cancel()` 通过停止令牌返回 `Cancelled` 且不再触发后续进度，`max_attempts > 1` 时仅对 `Network / HttpStatus` 重试。已知总大小时最后一次进度在哈希与落盘成功后才出现。

安装由 `apply_update(package, strategy)` 显式完成：由调用方决定落地方式（Windows NSIS 静默安装 / 绿色包整树替换 / AppImage / .app 交换，或应用自实现的 Sparkle 等策略）。单参 `apply_update(package)` 已标记 `[[deprecated("use ApplyStrategy")]]`，默认分发仅为兼容旧调用方；新代码必须显式传策略，CI 会静态检查生产代码不再调用该重载。

## 12. 版本

`fns/kernel/version.h`：`kVersionString` 当前为 `0.1.0`；内核、生成器与更新模块版本相互独立。

## 13. 生命周期与线程约束

1. `Runtime` 必须先 `initialize()` 再取窗口/WebView；`assets()` 在初始化前也可安全调用（空提供者）。
2. WebView 回调、托盘回调与菜单回调均在平台 UI 线程触发；工作线程结果请经 `Platform::post` 回到 UI 线程。
3. `AssetProvider` 必须比绑定它的 WebView 活得久；`Runtime` 内部按此顺序析构。
4. 崩溃重建会销毁并重建 WebView 与 IPC 桥，持有其裸指针的调用方需要重新获取。
5. UI 线程亲和的 Runtime API（`show_file_dialog` / `request_file_dialog` 等）在 Worker 线程调用会得到 `false` / `wrong_thread` 错误码而非崩溃或静默失败；命令侧改标 `thread = "main"`，或经 `ctx.runtime` 把请求 post 回 UI 线程。命令处理器一律通过 `CommandContext` 取宿主与来源窗口，不允许再向应用侧全局变量塞 `Runtime*`。
