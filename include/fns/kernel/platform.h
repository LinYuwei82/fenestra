#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/accessibility.h"
#include "fns/kernel/dialog.h"
#include "fns/kernel/menu.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/secret_store.h"
#include "fns/kernel/status.h"
#include "fns/kernel/tray.h"
#include "fns/kernel/webview.h"
#include "fns/kernel/window.h"

namespace fns::kernel {

// 平台与 WebView 后端信息。supported 为 false 表示当前仅有占位实现。
struct PlatformInfo {
    std::string_view name;
    std::string_view webview;
    bool supported = false;
};

// 模态确认框：标题、正文与按钮文案。空文案由后端回落为系统默认。
// 用于框架级退出拦截；必须在平台 UI 线程调用，返回 true 表示用户点确认。
// save_label 仅三选一模式（confirm_save_dialog）使用。
struct ConfirmDialogOptions {
    std::string title;
    std::string message;
    std::string confirm_label;
    std::string cancel_label;
    std::string save_label;
};

// 三选一确认结果：保存后继续 / 放弃修改继续 / 取消。
enum class ConfirmDialogChoice { Save, Discard, Cancel };

// 系统会话结束通知。Query 是唯一可能取消的阶段（当前仅 Windows）；
// End 是最终通知，proceeding=false 表示另一个应用或用户取消了本次会话结束。
// SIGTERM、logind/GTK 的注销与关机通知均为 End/不可取消，不能伪装成 Query。
enum class SessionEndPhase { Query, End };
enum class SessionEndReason { Unknown, Shutdown, Logoff, Sigterm };
struct SessionEndInfo {
    SessionEndPhase phase = SessionEndPhase::End;
    SessionEndReason reason = SessionEndReason::Unknown;
    // 稳定的实际来源名，如 wm_queryendsession / gtk_query_end / sigterm。
    std::string_view source = "unknown";
    bool cancelable = false;
    bool critical = false;
    // 仅 End 有意义：对应 WM_ENDSESSION 的 wParam；非 Windows 最终通知为 true。
    bool proceeding = true;
};
using SessionEndHandler = std::function<bool(const SessionEndInfo&)>;

// 平台抽象：创建窗口 / WebView、驱动主循环、请求退出。
// 实现位于 src/platform/<os>/，三平台保持同一接口。
class Platform {
   public:
    virtual ~Platform() = default;

    virtual PlatformInfo info() const = 0;
    virtual Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) = 0;
    virtual Result<std::unique_ptr<WebView>> create_webview(Window& window) = 0;

    // WebView 用户数据目录：必须在创建 WebView 之前调用。
    // app_id 用于派生默认目录，override_dir（UTF-8）为空时使用默认值。
    // 默认实现忽略；目前仅 WebView2 后端使用，其他后端无此概念。
    virtual void configure_webview_user_data(std::string_view app_id,
                                             std::string_view override_dir) {
        (void)app_id;
        (void)override_dir;
    }

    // 进入主循环，返回进程退出码；无头平台立即返回 0。
    virtual int run() = 0;
    // 退出主循环，任一线程可直调（三实后端同契约，狗粮 #22）：run 已起＝win32
    // 经 post 通道在 UI 线程 PostQuitMessage、cocoa 直投 stop+wake、x11gtk
    // gtk_main_quit——均只停循环不销毁窗（#21 销毁语义独立）；run 未起＝置旗，
    // 随后的 run() 入口直返 0。fire-and-forget，不同步等待兑现。
    virtual void quit() = 0;

    // 最后一个窗口关闭后是否退出应用：默认 YES（对齐 Tauri 等跨平台框架
    // 语义，mdpad 狗粮实测 Dock 驻留违背普通用户预期）；托盘常驻类应用
    // 可置 false。三实后端同契约（狗粮 #21）：win32 在 WM_DESTROY 经平台
    // 存活窗集合判定、x11gtk 在 destroy 信号按 windows_ 空集判定、cocoa 经
    // 真窗口枚举——任一框架顶层窗销毁只摘登记，仅当无其余存活框架顶层窗
    // 且本开关为 YES 时主循环才退出。默认实现忽略（无头/占位后端无此概念）。
    virtual void set_exit_on_last_window_closed(bool exit) { (void)exit; }

    // 应用退出拦截（与窗口关闭拦截互补）：armed 后用户发起的应用终止
    // （macOS Cmd+Q / 菜单「退出」/ Dock 退出）被悬置并回调一次。
    // handler 返回 true 表示本次直接放行；返回 false 表示已拦截（用户取消，
    // 或正在异步确认，确认后调用 request_app_terminate() 重入）。
    // handler 为空表示解除拦截（默认，行为不变）。
    // 目前仅 macOS 实现——Windows/Linux 没有系统级「退出应用」手势，普通
    // 窗口关闭由 close 拦截覆盖。Windows WM_QUERYENDSESSION（关机/注销）和
    // Linux systemd 登出/关机信号尚未覆盖，不能视为会话结束保护。
    virtual void set_quit_request_handler(std::function<bool()> handler) { (void)handler; }

    // 当前后端是否支持应用级退出拦截。为 false 时 Runtime 不会 arm 普通退出
    // handler，应用配置 quit_guard 也不会用于 Cmd+Q 等手势（避免假装支持）。
    virtual bool quit_guard_supported() const { return false; }

    // 系统会话结束：Windows 为 WM_QUERYENDSESSION/WM_ENDSESSION；Linux 为
    // SIGTERM、logind PrepareForShutdown 与 GTK query-end。handler 在 UI 线程
    // 调用；仅 Query 阶段的返回值有意义（true 允许，false 否决）。End 阶段的
    // 返回值被忽略，此时不能再取消结束。传空 handler 解除接线。
    virtual void set_session_end_handler(SessionEndHandler handler) { (void)handler; }

    // 是否能在 Query 阶段同步否决系统会话结束。当前只有 Win32 为 true；
    // SIGTERM、logind 与 GTK query-end 都只能通知/争取有限保存时间。
    virtual bool session_end_query_supported() const { return false; }

    // 重新进入应用终止流程。调用方保证本次已由用户确认；macOS 实现为异步
    // [NSApp terminate:]，下一次 applicationShouldTerminate 直接放行。
    virtual void request_app_terminate() {}

    // 模态确认框：返回 true 表示确认。必须在平台 UI 线程调用。
    // 默认实现视为确认（无对话框能力的后端不应被 quit guard 使用）。
    virtual bool confirm_dialog(Window& window, const ConfirmDialogOptions& options) {
        (void)window;
        (void)options;
        return true;
    }

    // 三选一确认框：保存 / 不保存 / 取消。返回 Save 表示用户选择先保存，
    // 调用方负责同步落盘。默认实现退化为二选一：选择确认返回 Discard，
    // 取消返回 Cancel，绝不假装保存成功。必须在平台 UI 线程调用。
    virtual ConfirmDialogChoice confirm_save_dialog(Window& window,
                                                    const ConfirmDialogOptions& options) {
        return confirm_dialog(window, options) ? ConfirmDialogChoice::Discard
                                               : ConfirmDialogChoice::Cancel;
    }

    // 从任意线程投递任务到平台主线程执行。
    // 无头/占位后端可直接执行或丢弃，调用方不应依赖其调度语义。
    virtual void post(std::function<void()> task) = 0;

    // 当前线程是否平台 UI 线程（post 任务的实际执行线程）。默认 true：
    // 无头/占位后端无事件循环，一律按 UI 线程处理，保持命令直调语义；
    // 真实后端按主循环线程判定，run() 未启动前的装配期同样按 UI 线程处理。
    virtual bool running_on_ui_thread() const { return true; }

    // 诊断/测试入口：让指定 WebView 触发一次崩溃回调，用于验证隔离与重启链路。
    // 后端不支持时返回 false；调用方不得在返回后继续使用该 WebView。
    virtual bool simulate_webview_crash(WebView& view) {
        (void)view;
        return false;
    }

    // 诊断/测试入口：向指定 WebView 投递一次文件拖放。Windows 走已注册的
    // IDropTarget（合成 CF_HDROP），其余后端无法模拟时返回 false。
    virtual bool simulate_file_drop(WebView& view, std::vector<std::string> paths) {
        (void)view;
        (void)paths;
        return false;
    }

    // ---------- 无障碍（可选能力）----------
    // 默认实现统一表示“当前后端不支持”，真实后端按平台覆盖。
    virtual AccessibilitySupport accessibility_support() const { return {}; }
    virtual AccessibilityPreferences accessibility_preferences() const { return {}; }

    // ---------- 系统集成（可选能力）----------
    // 默认实现统一表示“当前后端不支持”，真实后端按平台覆盖，
    // 这样新增能力不会破坏无头与占位后端。
    virtual bool tray_supported() const { return false; }
    virtual bool tray_show(const TrayOptions&) { return false; }
    virtual void tray_hide() {}
    virtual bool tray_set_tooltip(std::string_view) { return false; }
    virtual bool tray_set_menu(const Menu&) { return false; }
    // 注册托盘回调；平台后端保存并在 UI 线程触发。
    virtual void tray_set_handlers(std::function<void()>, std::function<void(std::string_view)>) {}
    // 系统通知；不支持时返回 false。
    virtual bool notify(const Notification&) { return false; }
    // 剪贴板纯文本读写；不支持的平台返回 false / nullopt。
    virtual bool clipboard_set_text(std::string_view) { return false; }
    virtual std::optional<std::string> clipboard_get_text() const { return std::nullopt; }
    // HTML / 图片剪贴板：图片统一以与字节序无关的 PNG 字节读写。
    // plain_text 为空时只写 HTML；不支持的平台返回 false / nullopt。
    virtual bool clipboard_set_html(std::string_view, std::string_view = {}) { return false; }
    virtual std::optional<std::string> clipboard_get_html() const { return std::nullopt; }
    virtual bool clipboard_set_image_png(std::string_view) { return false; }
    virtual std::optional<std::string> clipboard_get_image_png() const { return std::nullopt; }
    // 系统钥匙串：service/account 定位凭据；不支持时返回 false / nullopt。
    virtual bool secret_write(const Secret&) { return false; }
    virtual std::optional<std::string> secret_read(std::string_view, std::string_view) const {
        return std::nullopt;
    }
    virtual bool secret_delete(std::string_view, std::string_view) { return false; }
    // 为窗口安装应用菜单栏；命令选择经回调回传。
    virtual bool set_menu_bar(Window&, const Menu&, std::function<void(std::string_view)>) {
        return false;
    }
    // 平台原生深链接投递（macOS AppleEvent kAEGetURL）。
    // Windows/Linux 的协议启动通过新进程命令行传递，运行期无系统推送，返回 NotSupported。
    virtual Status install_deep_link_handler(std::string_view,
                                             std::function<void(std::string_view)>) {
        return Status::NotSupported;
    }

    // 平台原生文件打开投递（macOS AppleEvent kAEOpenDocuments）。
    // Windows/Linux 的双击文档走新进程命令行 + 单实例转发，运行期无系统推送，
    // 返回 NotSupported。回调在平台 UI 线程触发，一次批量给出绝对路径。
    virtual Status install_file_open_handler(std::function<void(std::vector<std::string>)>) {
        return Status::NotSupported;
    }

    // 文件对话框（打开/多选/保存/选目录）；不支持的后端返回 false 且不触发回调。
    // 受理后回调恰在平台 UI 线程触发一次；取消/失败 confirmed=false 且 paths 为空。
    virtual bool dialog_supported() const { return false; }
    virtual bool show_file_dialog(Window&, const FileDialogOptions&, FileDialogCallback) {
        return false;
    }

    // ---------- 全局快捷键（可选能力，#8 WP1，见 fns/kernel/hotkey.h）----------
    // 默认实现表示"当前后端不支持"，无头/占位后端零破坏。
    // combo 文本（"Ctrl+Alt+M"）由后端经 parse_hotkey_combo 归一为原生编码；
    // 重复 id＝替换（后端内部先卸后装）；combo 被其他进程占用返回
    // Status::Conflict（Win ERROR_HOTKEY_ALREADY_REGISTERED / X11 BadAccess）。
    // macOS 为旁路监听（CGEventTap），系统层面探测不到跨进程占用，同组合
    // 多应用并存同时触发——后端只在进程内同组合重复挂载时返回 Conflict。
    // macOS 未授辅助功能权限返回 Status::Forbidden，不得假成功。
    // on_hit 契约：可在平台原生触发现场同步调用（Win32 WM_HOTKEY、
    // CGEventTap 回调、X11 GDK 事件过滤），回调现场必须轻量且禁止阻塞；
    // Runtime 侧统一经 Platform::post 切 UI 线程后再触发应用回调与
    // hotkey.pressed（裁决点 A②）。unregister 返回后不得再触发该 id。
    virtual bool hotkey_supported() const { return false; }
    virtual Status register_hotkey(std::string_view, std::string_view, std::function<void()>) {
        return Status::NotSupported;
    }
    virtual bool unregister_hotkey(std::string_view) { return false; }

    // ---------- 开机自启（可选能力，#8 WP2）----------
    // 默认实现表示"当前后端不支持"，无头/占位后端零破坏。
    // 应用标识（Win＝Run 值名、Linux＝autostart 桌面项文件名）由
    // configure_autostart 注入——Runtime::initialize 与 WebView2 用户数据目录
    // 同源解析后一次性传入（[app].identifier 优先，其次 [crash].app_id）；
    // macOS 走 SMAppService.mainApp（bundle 身份自带，无需注入）。
    // set 幂等：enable=true 一律覆盖写（含参数变更），enable=false 删除，
    // 删除不存在的项返回 Ok 不报错。
    // autostart_enabled 必须回读注册表/登录项/桌面文件的真实状态，不得用
    // 内存缓存——用户可能手动删除或被 GPO/MDM 策略关闭，UI 需如实反映；
    // 后端答不上来返回 nullopt（区别于 false）。set 成功 ≠ 系统一定拉起
    // （企业策略可能拦截），此为契约的一部分，文案归应用。
    // extra_args 原样拼进拉起命令行；macOS SMAppService 对主应用无带参拉起
    // 能力，mac 后端忽略该参数（如实分档）。
    virtual void configure_autostart(std::string_view app_id) { (void)app_id; }
    virtual bool autostart_supported() const { return false; }
    virtual Status set_autostart(bool enable, std::string_view extra_args) {
        (void)enable;
        (void)extra_args;
        return Status::NotSupported;
    }
    virtual std::optional<bool> autostart_enabled() const { return std::nullopt; }
};

// 无副作用平台：供测试与无头环境使用。
std::unique_ptr<Platform> make_null_platform();

// 三平台工厂。当前均为占位实现，返回 NotSupported；
// 工厂声明保持无条件，便于三平台后端在同一套接口下配平与编译验证。
std::unique_ptr<Platform> make_win32_platform();
std::unique_ptr<Platform> make_cocoa_platform();
std::unique_ptr<Platform> make_x11_platform();

// 跨平台命令行参数（UTF-8）：Windows 标准 main 的 argv 是 ANSI 代码页
// （mdpad 狗粮 #25：双击中文文件名路径损坏），此函数经 GetCommandLineW +
// CommandLineToArgvW 取宽字符命令行后转回 UTF-8；POSIX 直接拷贝 argv。
// 返回值含 argv[0]，下标语义与 main 的 argv 一致。
std::vector<std::string> platform_command_line_args(int argc, char** argv);

}  // namespace fns::kernel
