#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fns/kernel/about.h"
#include "fns/kernel/accessibility.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/config.h"
#include "fns/kernel/csp.h"
#include "fns/kernel/window.h"

namespace fns::kernel {

// Runtime 配置结构族（从 runtime.h 拆出以守 500 行门槛，仓库惯例「超限时优先
// 拆模块」）。runtime.h 直接包含本头，公共包含路径不变。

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
    // ---- 窗口状态持久化（WP3，docs/catchup-window-system.md §3.3，裁决 C）----
    // 窗口状态文件路径（框架私有 JSON，应用不解析；建议 userData 目录下，如
    // %APPDATA%\<app-id>\window_state.json）。空＝关闭该特性：不恢复、不快照。
    // 读写复用 StateStore（load 容错 + 临时文件原子替换）。
    std::filesystem::path window_state_file;
    // 装配期（create_window 之后逐窗）是否应用持久状态。默认开启：本特性的
    // 存在意义即恢复位置，未显式配置窗口的应用零成本受益；关闭时若
    // window_state_file 非空仍会在退出/关窗时积累快照，应用可择机经
    // window.apply_state 内置命令自行恢复。
    bool restore_on_start = true;
    // ---- 受控外部进程命令集（#9 WP1，docs/shell-http-commands.md §2 D1）----
    // Fenestra.toml [shell] 声明透传：allowed 为空＝shell.* 命令面整体不存在
    // （网关 NotFound，"未声明＝不注册"）；非空时 Runtime 装配期注册并逐条目
    // 展开 $APPDIR 前缀。应用侧直接调 register_shell_commands 不受此限。
    ShellConfig shell;
    // ---- 受控 http 代理命令集（#9 WP2，docs/shell-http-commands.md §2 D1）----
    // Fenestra.toml [http] 声明透传：allowed_hosts 为空＝http.fetch 命令面
    // 整体不存在（网关 NotFound）；非空时 Runtime 装配期注册并逐跳校验重定向。
    HttpConfig http;
};

}  // namespace fns::kernel
