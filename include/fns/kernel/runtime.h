#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "fns/kernel/about.h"
#include "fns/kernel/accessibility.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/command.h"
#include "fns/kernel/command_executor.h"
#include "fns/kernel/crash.h"
#include "fns/kernel/csp.h"
#include "fns/kernel/event.h"
#include "fns/kernel/external_event.h"
#include "fns/kernel/fs_scope.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/menu.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/secret_store.h"
#include "fns/kernel/security.h"
#include "fns/kernel/single_instance.h"
#include "fns/kernel/tray.h"
#include "fns/kernel/webview.h"
#include "fns/kernel/window.h"

namespace fns::kernel {

class DevReloader;
class DevMetricsPanel;
class SystemWatcher;

// 无障碍选项：窗口与 WebView 的可访问名称/角色，以及 Tab 焦点循环。
// 名称为空表示不改动该对象已有的名称。
struct AccessibilityOptions {
    std::string name;
    std::string webview_name;
    AccessibleRole role = AccessibleRole::Window;
    // 为真时 Tab 焦点限制在页面内首尾循环；为假时使用原生绕出行为。
    bool tab_cycle = false;
};

// 框架级退出拦截（默认流程）：框架负责遍历窗口、找出第一个脏窗口并激活它、
// 弹出确认框；注册了 save 回调时为「保存 / 不保存 / 取消」三选一，否则明确
// 降级为「不保存 / 取消」二选一。应用只提供 dirty 判定、可选同步保存与文案。
// 与 intercept_app_quit（兼容模式：只发布 app.quit_requested 交给前端）互斥，
// 同时配置时 quit_guard 优先。普通应用级终止手势目前仅 macOS 接入；
// Windows/Linux 的窗口关闭由 window.close_requested 拦截覆盖。系统会话结束
// 另见 RuntimeConfig::guard_session_end 与 app.session_end：只有 Windows
// 普通 WM_QUERYENDSESSION 能同步否决，其余平台/最终通知只能同步收尾。
struct QuitGuardOptions {
    // 是否启用框架级退出拦截。
    bool enabled = false;
    // 每窗口 dirty 判定（index 为窗口序号）。为空时读取 set_window_dirty 推入的
    // 每窗口标记（前端可经内置命令 window.set_dirty 更新）。
    std::function<bool(std::size_t index)> is_dirty;
    // 同步保存回调：在平台 UI 线程调用，index 为窗口序号；返回 true 表示该窗口
    // 的未保存内容已落盘。为空时退出确认不提供「保存」选项（明确降级为
    // 「不保存 / 取消」），会话结束的最终通知也不会调用保存，不会假装成功。
    std::function<bool(std::size_t index)> save;
    // 是否把窗口标题拼进提示正文；默认 true。
    bool include_window_name = true;
    // 文案覆盖：为空时使用框架默认（标题按应用名生成）。按钮文案同理。
    // 配置了 save 时，confirm_label 表示三选一里的「不保存」按钮。
    std::string title;
    std::string message;
    std::string confirm_label;
    std::string cancel_label;
    // 三选一的「保存」按钮文案；为空时默认「保存」。
    std::string save_label;
};

struct RuntimeConfig {
    WindowOptions window;
    std::string start_url;
    std::string start_html;
    // 目录资源根；非空时装配目录资源提供者。
    std::filesystem::path asset_root;
    // 自定义资源提供者（如构建期内嵌资源）。优先级高于 asset_root；
    // 环境变量 FNS_DEV_ASSETS 非空时会被开发目录覆盖。
    std::shared_ptr<AssetProvider> asset_provider;
    // 开发态热更新：资源目录指纹变化时重新加载 start_url / start_html。
    // 环境变量 FNS_DEV_RELOAD 为真时同样生效。
    bool dev_reload = false;
    // app:// 资源响应的内容安全策略；默认启用 kDefaultCsp，置空可关闭。
    std::string content_security_policy{kDefaultCsp};
    // connect-src 外部源白名单（如 https://api.example.com），默认空保持 'self'。
    // 只接受 http/https 精确 origin；非法项被忽略，不会放宽其他指令。
    std::vector<std::string> allowed_connect_origins;
    // 严格模式：始终使用生产策略，即使处于开发态也不放宽 CSP。
    // 环境变量 FNS_STRICT_CSP 为真时同样生效（CI 端到端测试固定开启）。
    bool strict_csp = false;
    // 是否同样向内联 start_html 注入 CSP meta（默认关闭，避免破坏内联脚本）。
    bool csp_inline_html = false;
    // 开发态指标面板：在每个窗口页面上叠加实时 metrics 浮层。
    bool dev_metrics_panel = false;
    // WebView 渲染进程崩溃后自动重建并重载最后导航目标；关闭时只发布事件。
    bool webview_auto_restart = true;
    // 单窗口允许的自动/手动重建次数上限，避免崩溃循环；超过后停止重建。
    unsigned webview_max_restarts = 3;
    // Worker 命令线程池大小；0 表示按硬件并发度取 2..8 的固定值。
    unsigned ipc_workers = 0;
    // 单实例：非空时启用。第二个进程把 startup_args 转发给首个进程并退出，
    // 由首个进程激活主窗口并发布转发事件。
    std::string single_instance_id;
    // 启动命令行（通常来自 main 的 argv），二次启动时转发给已运行实例。
    std::vector<std::string> startup_args;
    // 深链接 scheme（如 "fenestra"）；非空时解析启动与转发参数并发布 deep_link.opened。
    std::string deep_link_scheme;
    // 可打开文件扩展名（如 "md" / ".md"，大小写不敏感）：Windows/Linux 二次启动转发
    // 与冷启动 startup_args 里的绝对路径命中此清单时派生 file.opened（§10.2 的显式回退
    // 源；主源为进程内 register_file_association 登记清单）。两者皆空时不识别文件打开
    // （不猜），仅发 instance.forwarded 由应用自解析。
    std::vector<std::string> openable_extensions;
    // 收到转发命令行后是否激活主窗口，默认开启。
    bool activate_on_forward = true;
    // 最后一个窗口关闭后是否退出应用：默认开启（macOS 原生 NSApplication
    // 默认驻留 Dock，普通用户点关闭按钮预期即退出）；托盘常驻类应用可关闭。
    bool exit_on_last_window_closed = true;
    // 应用退出拦截：为真时安装平台退出拦截，用户 Cmd+Q / 菜单退出被悬置，
    // Runtime 发布 app.quit_requested；前端确认后调用内置命令 app.quit
    // （capability 同名）放行。默认关闭——未接线的应用会表现为「退不掉」，
    // 必须由应用显式开启并处理事件。当前仅 macOS 有实际拦截效果；Windows/Linux
    // 没有已实现的应用级终止处理器，也不覆盖 WM_QUERYENDSESSION / systemd
    // 会话结束，配置为 true 不等于获得关机、注销保护。
    bool intercept_app_quit = false;
    // 框架级退出拦截：配置后由框架完成「找脏窗口 → 激活 → 确认 → force 重入」。
    // macOS 覆盖 Cmd+Q 等普通退出；Windows 另覆盖可取消的 WM_QUERYENDSESSION；
    // Linux 会话结束/SIGTERM 只能发最终收尾通知，不能据此承诺取消。
    QuitGuardOptions quit_guard;
    // 系统会话结束时是否也使用 quit_guard 的 dirty 判定和同步确认框。
    // 默认 true；关闭后仅发布 app.session_end 事件，Windows Query 默认放行。
    // 事件不能替代同步 dirty 状态或原生确认框。
    bool guard_session_end = true;
    // 崩溃恢复：启用后安装全局处理器，捕获未处理异常与致命信号。
    bool crash_handler_enabled = true;
    // 崩溃报告目录；为空时只写 stderr，不落文件。
    std::filesystem::path crash_dump_dir;
    // 崩溃报告中的应用标识；为空时禁用崩溃处理器。
    std::string crash_app_id = "fenestra";
    // 崩溃报告中的应用版本；为空时使用内核版本 kVersionString。
    std::string crash_app_version;
    // 关于页：版本、构建号、更新状态与诊断路径，以及品牌与自定义页面。
    // 未配置时仍可打开默认关于页（框架级信息 + 空品牌区）。
    AboutOptions about;
    // 应用标识（如 com.example.demo）：用于派生 WebView2 用户数据目录。
    // 为空时回退 crash_app_id，再为空回退 "fenestra"；派生时做路径合法化。
    std::string app_id;
    // WebView2 用户数据目录覆盖值（UTF-8）：为空时使用
    // %LOCALAPPDATA%\<app-id>\WebView2；相对路径相对 %LOCALAPPDATA% 解析。
    std::string webview_user_data_dir;
    // 启动时应用的无障碍选项；默认只保留平台原生语义。
    AccessibilityOptions accessibility;
    // 是否把系统辅助功能偏好注入 WebView，并在变化时发布 accessibility.changed。
    bool forward_accessibility_preferences = true;
};

// 组合根：持有平台、窗口、WebView 与各子系统，只负责装配与生命周期。
// 支持多窗口：每个窗口拥有独立的 WebView 与 IPC 桥，共享命令/事件/安全策略。
class Runtime {
   public:
    Runtime(RuntimeConfig config, std::unique_ptr<Platform> platform);
    ~Runtime();

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    // 创建主窗口与 WebView，并按 asset_root 装配资源提供者。
    bool initialize();

    // 追加一个窗口及其 WebView/IPC 桥；start_url 为空时沿用 RuntimeConfig::start_url。
    // 失败返回 nullptr；成功返回的指针在 Runtime 生命周期内有效。
    Window* create_window(const WindowOptions& options, std::string_view start_url = {});

    // 显示窗口并进入平台主循环；未初始化时返回非零。
    int run();
    void quit();

    // 以下访问器均需在 initialize 之后调用。
    CommandRegistry& commands() noexcept;
    EventBus& events() noexcept;
    CapabilityPolicy& security() noexcept;

    // 进程级对话框临时放行表（WP5 / 狗粮 #17）：show_file_dialog /
    // request_file_dialog 用户确认选中路径后登记于此；内置 fs 命令注册时把
    // 同一实例放进 FsOptions::temporary_scope，roots 未命中按精确路径放行。
    // 仅本进程有效，不落盘、不跨重启。
    std::shared_ptr<FsTemporaryScope> fs_temporary_scope() const;
    AssetProvider& assets() noexcept;
    Platform& platform() noexcept;

    // 关于页能力：数据聚合、品牌注入与页面渲染。
    AboutService& about() noexcept;

    // 打开关于页窗口（使用 AboutService 当前页面与品牌）。
    // 窗口关闭不经过 window.close_requested 拦截；失败返回 false。
    bool show_about_window();

    // 重新渲染已经打开的关于页窗口：重新读取 AboutService 数据并加载页面。
    // 动作回调写回新状态（set_update_status）后调用；关于页未打开返回 false。
    bool refresh_about_window();

    // 第一个窗口及其附属对象；initialize 之前为 nullptr。
    Window* window() noexcept;
    WebView* webview() noexcept;
    IpcBridge* ipc() noexcept;

    // 多窗口访问：索引越界返回 nullptr。
    std::size_t window_count() const noexcept;
    Window* window_at(std::size_t index) noexcept;
    WebView* webview_at(std::size_t index) noexcept;

    // 更新原生窗口标题及 Runtime 缓存（quit_guard、崩溃诊断使用）。
    // 索引越界返回 false；title 按 UTF-8 原样传递。
    bool set_window_title(std::size_t index, std::string title);

    // 焦点与层级：request 失败或索引越界返回 false。
    bool focus_window(std::size_t index);
    bool set_window_parent(Window& child, Window* parent);
    bool set_window_modal(Window& window, bool modal);

    // 关闭指定窗口（绕过 close_requested 拦截）；索引越界返回 false。
    // 前端确认关闭走内置命令 window.close（capability 同名），最终经此完成。
    bool close_window(std::size_t index);

    // 每窗口 dirty 标记：供 quit_guard 使用；也可由前端经内置命令
    // window.set_dirty（payload {"index":N,"dirty":true|false}）更新。
    // 索引越界时忽略。配置了 quit_guard.is_dirty 回调时以回调为准。
    void set_window_dirty(std::size_t index, bool dirty);
    bool window_dirty(std::size_t index) const;

    // 定向事件投递：EventBus publish 恰一次 + 仅目标窗口回传事件帧（越界只 publish）。
    // 须在平台 UI 线程调用（Worker 命令经 platform().post 转投）。
    void deliver_topic_to_window(std::size_t index, const std::string& topic,
                                 const std::string& payload);

    // 单实例：initialize 之前调用（initialize 会按需自动调用）。
    // Disabled 表示未配置；Primary 取得主导权；Secondary 表示已把 startup_args
    // 转发给首个实例，调用方应直接退出 0；Failed 表示系统调用失败。
    InstanceState claim_instance();

    // 当前单实例角色；未配置时为 Disabled。
    InstanceState instance_state() const noexcept;

    // 让位（§7.1 relaunch 交接）：释放单实例主导权并停止监听，幂等，随后
    // claim_instance() 可重新竞取。updater::relaunch 前必须调用——POSIX 靠
    // execv + FD_CLOEXEC 天然释放，Windows 的 CreateProcessW 则存在新进程
    // 撞上存活互斥体被误判 Secondary 的竞态，必须先让位再拉起。
    void release_single_instance();

    // 安装平台原生深链接入口（macOS AppleEvent）；Windows/Linux 运行期无推送，
    // 返回 NotSupported。收到的 URL 在平台主线程发布 deep_link.opened 并激活主窗口。
    Status enable_deep_link_events();

    // 安装平台原生文件打开入口（macOS AppleEvent kAEOpenDocuments）；Windows/Linux
    // 的双击文档经单实例转发命令行，运行期无系统推送，返回 NotSupported。
    // 收到的路径在平台主线程发布 file.opened（payload 为路径 JSON 数组）并激活主窗口。
    // 启动早期收到的路径同时进入待处理队列，见 take_pending_documents()。
    Status enable_file_open_events();

    // 取走启动阶段收到的待处理文档（绝对路径）。前端就绪后调用一次即可补齐
    // 页面尚未注册事件监听时丢失的打开请求；取走后队列清空，之后只走 file.opened。
    // 兼容薄壳：等价于 take_pending_external_events(FileOpen) 展平路径，并置 FileOpen drained。
    std::vector<std::string> take_pending_documents();

    // 取走冷启动期间缓冲的外部事件（页面就绪补齐）。kind 为 nullopt 时取全部类别，
    // 否则只取该类别；两者都会把对应 kind 置为 drained（此后不再入缓冲）。
    std::vector<ExternalEvent> take_pending_external_events(
        std::optional<ExternalEventKind> kind = std::nullopt);

    // 托盘图标：首次调用时按平台创建；无头后端 supported() 为 false。
    TrayIcon& tray() noexcept;

    // 系统通知；平台不支持或内容非法时返回 false。
    bool notify(const Notification& notification);

    // 剪贴板纯文本读写；不支持的平台返回 false / nullopt。
    bool set_clipboard_text(std::string_view text);
    std::optional<std::string> clipboard_text() const;

    // HTML / 图片剪贴板；图片统一以 PNG 字节读写。不支持的平台返回 false / nullopt。
    bool set_clipboard_html(std::string_view html, std::string_view plain_text = {});
    std::optional<std::string> clipboard_html() const;
    bool set_clipboard_image_png(std::string_view png_bytes);
    std::optional<std::string> clipboard_image_png() const;

    // 在指定窗口执行脚本并异步回传结果；索引越界或后端不支持返回 false。
    bool eval_script(std::string_view script, EvalCallback callback, std::size_t index = 0);

    // 把指定窗口页面导出为 PDF；索引越界或后端不支持返回 false。
    bool export_pdf(std::string_view path, PdfExportCallback callback = {}, std::size_t index = 0);

    // 注册拖放文件回调；索引越界返回 InvalidArgument，后端不支持返回 NotSupported。
    Status set_file_drop_handler(FileDropCallback callback, std::size_t index = 0);

    // 执行标准编辑命令（通常由菜单标准项触发）；索引越界返回 InvalidArgument。
    Status perform_standard_edit(StandardEditCommand command, std::size_t index = 0);

    // 文件对话框：在指定窗口（默认第一个窗口）上弹出打开/多选/保存/选目录面板。
    // 必须在 UI 线程调用（与创建窗口的线程一致）；从 Worker 线程调用会返回 false，
    // 并记录 dialog.wrong_thread 日志。Worker 命令应标注 FNS_COMMAND_ARGS(thread = "main")。
    // 选项非法、窗口不存在或平台不支持时返回 false 且不触发回调；受理后回调
    // 恰在平台 UI 线程触发一次，取消/失败 confirmed=false 且 paths 为空。
    bool show_file_dialog(const FileDialogOptions& options, FileDialogCallback callback,
                          std::size_t index = 0);

    // 诊断版对话框入口：失败不靠日志反查，直接回结构化错误。线程误用返回
    // WrongThread（detail 给出修复指引），其余 InvalidArgument / NotFound /
    // NotSupported 均带三要素 detail（发生了什么 + 具体值 + 改哪里）。
    // Worker 命令等待用户应答时应配合 interactive 豁免超时。
    std::expected<void, CommandError> request_file_dialog(const FileDialogOptions& options,
                                                          FileDialogCallback callback,
                                                          std::size_t index = 0);

    // 对话框能力是否可用（平台后端是否实现）。
    bool dialog_supported() const noexcept;

    // 打印第一个窗口的页面；无 WebView 时返回 false。
    bool print_page();

    // 初始化后实际生效的 CSP（开发态回环地址会放宽，严格模式保持生产策略）。
    std::string_view content_security_policy() const noexcept;

    // 上次启动留下的最近一条崩溃记录；initialize 时读取，未启用/无记录为 nullopt。
    // 同时以主题 "crash.recovered" 发布原始 JSON（payload 为文件内容）。
    const std::optional<CrashRecord>& last_crash() const noexcept;

    // 主动重建指定窗口的 WebView（保留窗口与 IPC 桥重建），并重载最后导航目标。
    // 索引越界、平台不可用或已达重启上限时返回 false。
    bool restart_webview(std::size_t index);

    // 指定窗口已发生的 WebView 重建次数；索引越界返回 0。
    unsigned webview_restart_count(std::size_t index) const noexcept;

    // 系统钥匙串：按 service/account 读写凭据；不支持的平台返回 false / nullopt。
    bool set_secret(const Secret& secret);
    std::optional<std::string> secret(std::string_view service, std::string_view account) const;
    bool delete_secret(std::string_view service, std::string_view account);

    // 为全部窗口（含之后新建的窗口）安装应用菜单栏。
    // 命令选择以主题 "menu.command" 发布到 EventBus，payload 为命令 id。
    bool set_menu_bar(Menu menu);
    const Menu& menu_bar() const noexcept;

    // ---------- 无障碍 ----------
    // 平台无障碍能力声明；无头后端全部为 false。
    AccessibilitySupport accessibility_support() const noexcept;
    // 最近一次读取的系统偏好（initialize 后有效）。
    AccessibilityPreferences accessibility_preferences() const noexcept;
    // 应用无障碍选项并把偏好注入该窗口 WebView。
    // 任一子项不受支持返回 NotSupported；索引越界或窗口缺失返回 InvalidArgument。
    Status apply_accessibility(const AccessibilityOptions& options, std::size_t index = 0);
    // 把键盘焦点移入 WebView；索引越界或后端不支持返回 false。
    bool focus_webview(std::size_t index = 0);
    // 重新读取系统偏好，发布 accessibility.changed 并推送到全部 WebView。
    void refresh_accessibility();

   private:
    // 单窗口槽位：析构顺序为指标面板 -> IPC 桥 -> WebView -> 窗口，回调不会悬空。
    struct WindowSlot {
        std::unique_ptr<Window> window;
        std::unique_ptr<WebView> webview;
        std::unique_ptr<IpcBridge> ipc;
        std::unique_ptr<DevMetricsPanel> metrics_panel;
        // 最近一次导航目标：WebView 崩溃重建后据此恢复页面。
        std::string last_url;
        std::string last_html;
        // 窗口标题：崩溃报告据此记录“当前窗口”。
        std::string title;
        // 无障碍选项：WebView 重建后据此恢复注入的名称与角色。
        AccessibilityOptions accessibility;
        unsigned restarts = 0;
        // 应用推入的 dirty 标记；quit_guard.is_dirty 为空时作为判定来源。
        bool dirty = false;
        // 原生关闭已发生、资源待拆除的墓碑标记：槽位不删除以保持索引稳定
        // （window.self_info / 事件定向按 index 过滤），但不再参与焦点、
        // dirty 扫描、崩溃重建与外部事件目标选择。
        bool closed = false;
    };

    bool add_window(const WindowOptions& options, std::string_view url, std::string_view html);
    // 在槽位上创建 WebView、IPC 桥与指标面板，并注册崩溃回调。
    bool attach_webview(WindowSlot& slot, std::size_t index, std::string_view url,
                        std::string_view html);
    // 崩溃回调：发布事件并按配置投递重建任务。
    void on_webview_crashed(std::size_t index);
    // 把当前菜单栏安装到指定窗口；菜单为空时跳过。
    void apply_menu_bar(WindowSlot& slot);
    // 把系统偏好与窗口语义注入指定槽位的 WebView。
    void push_accessibility(WindowSlot& slot);
    // 读取系统偏好并按需启动监听；析构前必须停止。
    void start_accessibility_watching();
    void stop_accessibility_watching();
    // 安装崩溃处理器、读取上次崩溃并写入版本/平台/窗口上下文。
    void initialize_crash_handling();
    // 首个实例收到转发命令行：激活主窗口并发布事件。
    void on_forwarded_command(const InstanceCommandLine& args);
    // 内核主题投递：EventBus publish 一次 + 各窗口 IPC 桥回传事件帧。
    void deliver_topic(const std::string& topic, const std::string& payload);
    // 外部文件/argv 的目标：优先活动且仍打开的窗口，其次最近创建的打开窗口。
    std::size_t external_open_target_window() const;
    // 关闭拦截回调：发布 window.close_requested（payload 为 {"index":N}）。
    void on_close_requested(std::size_t index);
    // 窗口真实关闭回调（平台 UI 线程）：同步置槽位墓碑并失效 about 引用，
    // 发布 window.closed；资源拆除投递到平台主线程执行。
    void on_window_closed(std::size_t index);
    // 拆除已关闭槽位的指标面板 / IPC 桥 / WebView / 窗口（声明序逆序）。
    void detach_window_slot(std::size_t index);
    // 应用退出拦截回调：发布 app.quit_requested（空对象 payload）。
    void on_app_quit_requested();
    // 框架级退出拦截：找脏窗口 / 激活 / 确认 / force 重入终止。
    // 返回 true 表示本次直接放行；false 表示已拦截（取消或等待重入）。
    bool on_quit_guard_request();
    // 当前所有脏窗口索引（按窗口顺序）。
    std::vector<std::size_t> dirty_window_indices() const;
    // 依次调用 quit_guard.save 同步保存全部脏窗口；任一失败返回 false。
    // 未注册 save 回调时返回 false（调用方不应在此时声称保存成功）。
    bool save_dirty_windows();
    // 系统会话结束：发布同步 app.session_end 事件；仅可取消 Query 使用
    // quit_guard 的 dirty 判定与确认框，End/不可取消通知始终放行。
    bool on_session_end(const SessionEndInfo& info);
    // 组合根统一入口：当前是否启用框架级退出拦截。
    bool quit_guard_active() const noexcept;
    // 组装确认框文案（应用覆盖优先，否则按应用名给默认）。
    ConfirmDialogOptions quit_guard_dialog_options(std::size_t index) const;
    // 注册内置 window.close / app.quit 命令（runtime_window.cpp）。
    void register_window_commands();
    // 注册内置 about.info / about.open 命令（runtime_about.cpp）。
    void register_about_commands();
    // 统一外部事件发布管线（instance_runtime.cpp）：目标选择（external_open_target_window）
    // → activate_on_forward 激活 → 定向投递既有主题 → pending 缓冲（drained 前）。
    // topic/payload 形状保持前端契约不变（deep_link.opened 裸串、file.opened/instance.forwarded
    // JSON 数组）。每个归一化事件 EventBus 恰 publish 一次。
    void publish_external_event(const ExternalEvent& event);
    // 从参数批识别意图：深链接 scheme 命中 → DeepLink；绝对路径且扩展名 ∈
    // 合并清单（register_file_association 派生 ∪ RuntimeConfig.openable_extensions）
    // → FileOpen（一批）。清单皆空时不识别文件（不猜）。返回不含 ArgvForward 原始批。
    std::vector<ExternalEvent> classify_instance_forward(const std::vector<std::string>& args,
                                                         ExternalEventSource source) const;
    // 冷启动首实例自带的深链接/文档：经 classify 发布（首实例无 instance.forwarded 原始批）。
    void publish_startup_external_events();
    // 平台文件打开回调：缓冲启动期路径、激活目标窗口并发布 file.opened。
    void on_files_opened(std::vector<std::string> paths);

    RuntimeConfig config_;
    std::unique_ptr<Platform> platform_;
    // 创建/初始化 Runtime 的 UI 线程；平台窗口与对话框都要求同线程调用。
    std::thread::id ui_thread_id_;
    // Worker 命令线程池：必须先于窗口槽位停止，避免回调落到已销毁的 IPC 桥。
    std::unique_ptr<CommandExecutor> executor_;
    // 关于页能力必须先于 assets_ 构造、晚于 assets_ 析构：
    // 资源包装器持有它的引用。
    AboutService about_;
    // assets_ 必须先于窗口槽位声明：槽位析构时 WebView 仍可安全读取资源。
    std::shared_ptr<AssetProvider> assets_;
    std::vector<WindowSlot> windows_;
    // 析构令牌：主线程排队的槽位拆除块在 Runtime 析构后不得再触碰 this。
    std::shared_ptr<std::atomic<bool>> window_teardown_alive_{
        std::make_shared<std::atomic<bool>>(true)};
    // 退出确认已通过、等待重入终止：第二次 applicationShouldTerminate 直接放行。
    bool quit_guard_force_ = false;
    // 开发态热更新器：析构时先于窗口槽位停止轮询线程。
    std::unique_ptr<DevReloader> dev_reloader_;
    CommandRegistry commands_;
    EventBus events_;
    CapabilityPolicy security_;
    // 对话框逐文件临时放行表（见 fs_temporary_scope()）。
    std::shared_ptr<FsTemporaryScope> fs_scope_{std::make_shared<FsTemporaryScope>()};
    // tray_ 最后声明：析构早于 platform_，避免回调落到已释放后端。
    std::unique_ptr<TrayIcon> tray_;
    Menu menu_bar_;
    // 单实例监听最后声明：析构最早，先停止监听线程再销毁窗口与平台。
    std::unique_ptr<SingleInstance> single_instance_;
    InstanceState instance_state_ = InstanceState::Disabled;
    bool instance_attempted_ = false;
    // 关于页窗口索引与刷新序号：refresh 用序号绕过 WebView 缓存。
    std::optional<std::size_t> about_window_index_;
    unsigned about_refresh_sequence_ = 0;
    // 最近获得焦点的窗口槽位；仅用于外部打开路由，不是持久窗口身份。
    std::size_t active_window_index_ = 0;
    // 启动阶段收到的外部事件（深链接/文档/转发批），供前端就绪后补齐；取走后不再缓冲。
    // 取代原 pending_documents_ + documents_drained_（无锁、无界、只覆盖文档）。见 §4。
    ExternalEventPending pending_external_;
    // 上次启动的崩溃记录；仅用于向应用暴露，不参与生命周期管理。
    std::optional<CrashRecord> last_crash_;
    // 系统偏好快照与变化监听；最后声明，析构早于窗口与平台。
    AccessibilityPreferences accessibility_;
    std::unique_ptr<SystemWatcher> accessibility_watcher_;
};

}  // namespace fns::kernel
