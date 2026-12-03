#include "fns/kernel/runtime.h"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/dev_metrics_panel.h"
#include "fns/kernel/dev_reload.h"
#include "fns/kernel/log.h"
#include "fns/kernel/system.h"
#include "fns/kernel/version.h"

namespace fns::kernel {
namespace {

// 空资源提供者：initialize 之前与未配置 asset_root 时使用，读取一律返回空。
class NullAssetProvider final : public AssetProvider {
   public:
    std::optional<std::string> load(std::string_view) const override { return std::nullopt; }
};

// 开发态资源覆盖：设置 FNS_DEV_ASSETS 后直接读目录，前端改动无需重新嵌入。
std::filesystem::path dev_asset_root() {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "FNS_DEV_ASSETS") != 0 || value == nullptr) {
        return {};
    }
    const std::filesystem::path root(value);
    std::free(value);
    return root;
#else
    const char* value = std::getenv("FNS_DEV_ASSETS");
    return value != nullptr ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}

// 读取布尔型环境变量：1/true/on/yes 视为开启。
bool env_flag(const char* name) {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return false;
    }
    const std::string text(value);
    std::free(value);
#else
    const char* raw = std::getenv(name);
    if (raw == nullptr) {
        return false;
    }
    const std::string text(raw);
#endif
    return text == "1" || text == "true" || text == "on" || text == "yes";
}

// 读取字符串型环境变量；未设置时返回空串。
std::string env_string(const char* name) {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return {};
    }
    std::string text(value);
    std::free(value);
    return text;
#else
    const char* raw = std::getenv(name);
    return raw == nullptr ? std::string{} : std::string(raw);
#endif
}

}  // namespace

Runtime::Runtime(RuntimeConfig config, std::unique_ptr<Platform> platform)
    : config_(std::move(config)),
      platform_(std::move(platform)),
      ui_thread_id_(std::this_thread::get_id()),
      executor_(std::make_unique<CommandExecutor>(config_.ipc_workers)),
      about_(config_.about),
      assets_(std::make_shared<NullAssetProvider>()) {
    // 命令上下文经注册表取宿主：经 invoke 执行的命令不再依赖应用侧全局指针。
    commands_.set_runtime(this);
}

Runtime::~Runtime() {
    // 先关闭析构令牌，再停各类回调源：主线程队列里尚未执行的
    // window.closed 拆除块据此跳过，不再触碰悬空 this。
    window_teardown_alive_->store(false);
    // 先停单实例监听，避免转发回调进入正在销毁的窗口与平台。
    if (single_instance_) {
        single_instance_.reset();
    }
    // 先停系统偏好监听与轮询线程，避免回调落到即将销毁的窗口与 IPC 桥。
    stop_accessibility_watching();
    if (dev_reloader_) {
        dev_reloader_->stop();
    }
    if (executor_) {
        executor_->stop();
    }
    windows_.clear();
}

bool Runtime::initialize() {
    if (!platform_) {
        return false;
    }

    // 初始化所在线程即 UI 线程：对话框等平台调用必须在同一线程执行。
    ui_thread_id_ = std::this_thread::get_id();
    initialize_crash_handling();

    // 单实例：未显式调用 claim_instance 时自动判定；从实例已转发命令行，不再创建窗口。
    if (!config_.single_instance_id.empty() && !instance_attempted_) {
        (void)claim_instance();
    }
    if (instance_state_ == InstanceState::Secondary || instance_state_ == InstanceState::Failed) {
        log_warn(
            "instance.not_primary",
            std::string("\"state\":") +
                (instance_state_ == InstanceState::Secondary ? "\"secondary\"" : "\"failed\""));
        return false;
    }

    const std::filesystem::path dev_root = dev_asset_root();
    if (!dev_root.empty()) {
        assets_ = make_directory_asset_provider(dev_root);
    } else if (config_.asset_provider) {
        assets_ = config_.asset_provider;
    } else if (!config_.asset_root.empty()) {
        assets_ = make_directory_asset_provider(config_.asset_root);
    }

    // 内置 Vite 集成：fns dev 注入回环开发服务器地址，优先于打包入口。
    const std::string dev_server_url = env_string("FNS_DEV_SERVER_URL");
    if (!dev_server_url.empty()) {
        config_.start_url = dev_server_url;
    }
    config_.strict_csp = config_.strict_csp || env_flag("FNS_STRICT_CSP");
    const bool dev_mode = !dev_root.empty() || !dev_server_url.empty();

    // 开发态仅对回环地址放宽 CSP；严格模式与生产路径始终使用严格策略。
    config_.content_security_policy = select_content_security_policy(
        config_.content_security_policy, dev_mode && !config_.strict_csp, config_.start_url);
    config_.content_security_policy =
        append_connect_origins(config_.content_security_policy, config_.allowed_connect_origins);

    // 默认对 app:// 的 HTML 资源注入 CSP；置空策略即关闭。
    // 关于页内置路由先于 CSP 包装接入，因此默认页同样受 CSP 约束。
    assets_ = make_about_asset_provider(assets_, about_);
    assets_ = make_csp_asset_provider(assets_, config_.content_security_policy);

    // 内置关窗命令（狗粮 #19）：前端收到 window.close_requested 确认后经此
    // 放行关闭。必须先于窗口创建注册，页面首帧即可调用。
    register_window_commands();
    // 内置关于页命令：about.info 取数据，about.open 打开默认/自定义页面。
    register_about_commands();

    // 最后窗口关闭即退出（狗粮实测：macOS 默认驻留 Dock 违背普通用户预期；
    // 托盘常驻类应用经 RuntimeConfig 关闭此语义）。
    platform_->set_exit_on_last_window_closed(config_.exit_on_last_window_closed);

    // 应用退出拦截。两种模式互斥：
    // - quit_guard：框架默认流程（找脏窗口/激活/确认/force 重入），应用只给
    //   dirty 判定与文案；仅在有应用级终止手势的后端生效。
    // - intercept_app_quit：兼容模式，只发布 app.quit_requested 交给前端。
    // 未接线的应用保持 Cmd+Q 直接退出的原有行为。
    if (config_.quit_guard.enabled) {
        if (platform_->quit_guard_supported()) {
            platform_->set_quit_request_handler([this] { return on_quit_guard_request(); });
        } else {
            log_warn("quit_guard.unsupported",
                     "\"platform\":\"" + std::string(platform_->info().name) + "\"");
        }
    } else if (config_.intercept_app_quit) {
        // 兼容模式：只发布事件，本次一律拦截；前端确认后走 app.quit 放行。
        platform_->set_quit_request_handler([this] {
            on_app_quit_requested();
            return false;
        });
    }

    // 会话结束与普通应用退出分开接线：Windows 即使没有 Cmd+Q 等价手势，也有
    // WM_QUERYENDSESSION；Linux 的 End 通知不依赖 quit_guard 是否支持普通退出。
    platform_->set_session_end_handler(
        [this](const SessionEndInfo& info) { return on_session_end(info); });

    // WebView2 用户数据目录：必须在任何窗口/WebView 创建之前完成配置。
    // 应用标识优先 [app].identifier，其次 [crash].app_id（再空由后端回退）。
    platform_->configure_webview_user_data(
        config_.app_id.empty() ? config_.crash_app_id : config_.app_id,
        config_.webview_user_data_dir);

    if (!add_window(config_.window, config_.start_url, config_.start_html)) {
        return false;
    }
    start_accessibility_watching();

    // 主实例：监听后续实例转发的命令行，回调切回平台主线程再激活窗口。
    if (instance_state_ == InstanceState::Primary && single_instance_) {
        const bool listening = single_instance_->listen([this](InstanceCommandLine args) {
            if (!platform_) {
                return;
            }
            platform_->post([this, args = std::move(args)] { on_forwarded_command(args); });
        });
        if (!listening) {
            log_warn("instance.listen_failed", "\"id\":\"" + config_.single_instance_id + "\"");
        }
    }

    // 首次启动自带的深链接同样发布事件；订阅者应在 initialize 之前注册。
    if (!config_.deep_link_scheme.empty() && !config_.startup_args.empty()) {
        publish_deep_links(config_.startup_args);
    }

    // 开发态热更新：仅在有可重载目标时启用，回调经平台主线程重载全部窗口。
    if (!dev_root.empty() && (config_.dev_reload || env_flag("FNS_DEV_RELOAD")) &&
        (!config_.start_url.empty() || !config_.start_html.empty())) {
        dev_reloader_ = std::make_unique<DevReloader>(dev_root, [this] {
            if (!platform_) {
                return;
            }
            platform_->post([this] {
                for (auto& slot : windows_) {
                    if (!slot.webview) {
                        continue;
                    }
                    if (!config_.start_url.empty()) {
                        (void)slot.webview->load_url(config_.start_url);
                    } else {
                        (void)slot.webview->load_html(config_.start_html);
                    }
                }
            });
        });
    }

    log_info("runtime.initialized",
             "\"windows\":" + std::to_string(static_cast<long long>(windows_.size())));
    return true;
}

bool Runtime::add_window(const WindowOptions& options, std::string_view url,
                         std::string_view html) {
    if (!platform_) {
        return false;
    }

    auto window = platform_->create_window(options);
    if (!window.has_value()) {
        return false;
    }

    WindowSlot slot;
    slot.window = std::move(*window);
    slot.last_url = std::string(url);
    slot.last_html = std::string(html);
    slot.title = options.title;
    slot.accessibility = config_.accessibility;

    const std::size_t index = windows_.size();
    windows_.push_back(std::move(slot));
    set_crash_window(options.title);
    apply_menu_bar(windows_.back());
    // 关闭拦截（狗粮 #19）：用户原生关闭时发布 window.close_requested，
    // 确认走内置命令 window.close -> close_window（绕过拦截）。
    windows_.back().window->set_close_request_handler([this, index] { on_close_requested(index); });
    // 真实关闭（含红点直接关闭、无拦截窗口）→ 槽位失效，修复关窗后
    // WebView/IPC 与槽位常驻（取证 debug-cocoa-exit-dirty.md）。
    windows_.back().window->set_closed_handler([this, index] { on_window_closed(index); });
    windows_.back().window->set_focus_handler([this, index] {
        active_window_index_ = index;
        // 窗口成为 key/前台窗口时，把原生键盘焦点交给它自己的 WebView。
        // 只响应当前窗口的焦点事件，不对其他窗口调用 focus()，避免抢焦点。
        if (index < windows_.size() && windows_[index].webview) {
            (void)windows_[index].webview->focus_webview();
        }
    });

    // WebView 可能不可用（例如运行时未安装）：窗口仍然保留，行为与 initialize 一致。
    (void)attach_webview(windows_.back(), index, url, html);
    (void)apply_accessibility(windows_.back().accessibility, index);
    return true;
}

bool Runtime::attach_webview(WindowSlot& slot, std::size_t index, std::string_view url,
                             std::string_view html) {
    if (!platform_ || !slot.window) {
        return false;
    }

    auto webview = platform_->create_webview(*slot.window);
    if (!webview.has_value()) {
        return false;
    }
    slot.webview = std::move(*webview);
    WebView& view = *slot.webview;

    // app:// 拦截需在首次导航前注册，否则首帧资源请求会落空。
    view.set_asset_provider(assets_.get());

    // IPC 桥必须先于页面加载建立，否则页面首帧的调用会丢失。
    // Worker 命令结果经平台消息循环切回 UI 线程再回包。
    slot.ipc = make_kernel_ipc_bridge(commands_, security_, events_, view, executor_.get(),
                                      [platform = platform_.get()](std::function<void()> task) {
                                          platform->post(std::move(task));
                                      },
                                      index, this);

    // 开发态指标面板：随窗口创建，析构早于 WebView。
    if (config_.dev_metrics_panel) {
        slot.metrics_panel = std::make_unique<DevMetricsPanel>(*platform_, view);
    }

    // 崩溃回调按槽位索引登记，重建后重新指向新的 WebView。
    view.on_crashed([this, index] { on_webview_crashed(index); });

    // 诊断事件：JSONL 由调用点无条件落盘；经 post_to_ui 切回 UI 线程推前端。
    // 桥先于 WebView 析构，alive 标记保证迟到的投递安全退出。
    IpcBridge* bridge = slot.ipc.get();
    view.on_diagnostic([bridge](std::string_view event, std::string_view url,
                                std::string_view reason, std::string_view hint) {
        if (bridge != nullptr) bridge->emit_diagnostic(event, url, reason, hint);
    });

    // 页面导航会重置注入脚本，导航完成后重新下发系统偏好与窗口语义。
    view.on_navigation_completed([this, index](bool) {
        if (index < windows_.size()) {
            push_accessibility(windows_[index]);
        }
    });

    // 内联 HTML 优先于 URL；导航失败不阻断创建，加载问题交由页面自身反馈。
    if (!html.empty()) {
        const std::string body = config_.csp_inline_html
                                     ? inject_csp_meta(html, config_.content_security_policy)
                                     : std::string(html);
        (void)view.load_html(body);
    } else if (!url.empty()) {
        (void)view.load_url(url);
    }
    push_accessibility(slot);
    return true;
}

Window* Runtime::create_window(const WindowOptions& options, std::string_view start_url) {
    const std::string_view url =
        start_url.empty() ? std::string_view(config_.start_url) : start_url;
    if (!add_window(options, url, {})) {
        return nullptr;
    }
    return windows_.back().window.get();
}

int Runtime::run() {
    if (windows_.empty() || !platform_) {
        return 1;
    }
    for (auto& slot : windows_) {
        if (slot.window && !slot.closed) {
            slot.window->show();
        }
    }
    return platform_->run();
}

void Runtime::quit() {
    if (platform_) {
        platform_->quit();
    }
}

CommandRegistry& Runtime::commands() noexcept { return commands_; }

EventBus& Runtime::events() noexcept { return events_; }

CapabilityPolicy& Runtime::security() noexcept { return security_; }

// 构造时即创建空资源提供者，因此 initialize 之前调用也安全。
AssetProvider& Runtime::assets() noexcept { return *assets_; }

AboutService& Runtime::about() noexcept { return about_; }

Platform& Runtime::platform() noexcept { return *platform_; }

Window* Runtime::window() noexcept { return window_at(0); }

WebView* Runtime::webview() noexcept { return webview_at(0); }

IpcBridge* Runtime::ipc() noexcept {
    return windows_.empty() ? nullptr : windows_.front().ipc.get();
}

std::size_t Runtime::window_count() const noexcept { return windows_.size(); }

Window* Runtime::window_at(std::size_t index) noexcept {
    return index < windows_.size() ? windows_[index].window.get() : nullptr;
}

WebView* Runtime::webview_at(std::size_t index) noexcept {
    return index < windows_.size() ? windows_[index].webview.get() : nullptr;
}

bool Runtime::focus_window(std::size_t index) {
    Window* target = window_at(index);
    if (target == nullptr || windows_[index].closed) {
        return false;
    }
    active_window_index_ = index;
    target->focus();
    // 原生 focus 回调通常已经完成转移；这里再补一次，覆盖不产生焦点回调
    // 或回调时序较早的平台。只操作目标窗口自己的 WebView。
    if (windows_[index].webview) {
        (void)windows_[index].webview->focus_webview();
    }
    set_crash_window(windows_[index].title);
    return true;
}

const std::optional<CrashRecord>& Runtime::last_crash() const noexcept { return last_crash_; }

void Runtime::initialize_crash_handling() {
    if (!config_.crash_handler_enabled || config_.crash_app_id.empty() || !platform_) {
        return;
    }
    if (!config_.crash_dump_dir.empty()) {
        last_crash_ = read_last_crash(config_.crash_dump_dir, config_.crash_app_id);
        if (last_crash_) {
            log_warn("crash.recovered",
                     "\"path\":\"" + json_escape(last_crash_->path.string()) + "\"");
            events_.publish("crash.recovered", last_crash_->json);
        }
    }
    const PlatformInfo info = platform_->info();
    const std::string version =
        config_.crash_app_version.empty() ? std::string(kVersionString) : config_.crash_app_version;
    const std::string platform_name = std::string(info.name) + "/" + std::string(info.webview);
    set_crash_context(version, platform_name, config_.window.title);
    if (!install_crash_handler(config_.crash_app_id, config_.crash_dump_dir)) {
        log_warn("crash.handler_install_failed");
    }
}

bool Runtime::set_window_parent(Window& child, Window* parent) { return child.set_parent(parent); }

bool Runtime::set_window_modal(Window& window, bool modal) { return window.set_modal(modal); }

TrayIcon& Runtime::tray() noexcept {
    if (!tray_) {
        tray_ = std::make_unique<TrayIcon>(*platform_);
    }
    return *tray_;
}

bool Runtime::print_page() {
    WebView* view = webview();
    return view != nullptr && view->print();
}

std::string_view Runtime::content_security_policy() const noexcept {
    return config_.content_security_policy;
}

bool Runtime::restart_webview(std::size_t index) {
    if (index >= windows_.size() || !platform_) {
        return false;
    }
    WindowSlot& slot = windows_[index];
    if (slot.closed || slot.window == nullptr) {
        return false;
    }
    if (slot.restarts >= config_.webview_max_restarts) {
        return false;
    }
    ++slot.restarts;

    // 严格按槽位声明顺序析构，避免遗留回调指向即将销毁的对象。
    slot.metrics_panel.reset();
    slot.ipc.reset();
    slot.webview.reset();

    const bool attached = attach_webview(slot, index, slot.last_url, slot.last_html);
    log_info("webview.restarted", "\"index\":" + std::to_string(static_cast<long long>(index)) +
                                      ",\"attempt\":" + std::to_string(slot.restarts) +
                                      ",\"ok\":" + (attached ? "true" : "false"));
    return attached;
}

unsigned Runtime::webview_restart_count(std::size_t index) const noexcept {
    return index < windows_.size() ? windows_[index].restarts : 0;
}

void Runtime::on_webview_crashed(std::size_t index) {
    if (index >= windows_.size() || !platform_) {
        return;
    }
    const std::string index_text = std::to_string(static_cast<long long>(index));
    events_.publish("webview.crashed", index_text);
    log_warn("webview.crashed", "\"index\":" + index_text);

    if (!config_.webview_auto_restart) {
        return;
    }
    if (windows_[index].restarts >= config_.webview_max_restarts) {
        log_warn("webview.restart_exhausted", "\"index\":" + index_text);
        return;
    }

    // 重建投递到平台主线程，避免在 WebView 自身的事件回调栈内销毁后端对象。
    platform_->post([this, index] {
        if (index < windows_.size()) {
            (void)restart_webview(index);
        }
    });
}

bool Runtime::set_secret(const Secret& secret) {
    if (!platform_ || validate_secret(secret) != Status::Ok) {
        return false;
    }
    return platform_->secret_write(secret);
}

std::optional<std::string> Runtime::secret(std::string_view service,
                                           std::string_view account) const {
    return platform_ ? platform_->secret_read(service, account) : std::nullopt;
}

bool Runtime::delete_secret(std::string_view service, std::string_view account) {
    return platform_ ? platform_->secret_delete(service, account) : false;
}

}  // namespace fns::kernel
