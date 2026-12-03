// Runtime / App 生命周期检查：使用无副作用平台，验证组合根装配与主循环收尾。
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/app.h"
#include "fns/kernel/runtime.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

fns::kernel::RuntimeConfig make_config() {
    fns::kernel::RuntimeConfig config;
    config.window.title = "runtime_test";
    config.window.width = 320;
    config.window.height = 200;
    config.start_url = "about:blank";
    config.dev_metrics_panel = true;
    return config;
}

// 承载平台原生文件打开回调的假平台：其余能力委托给 null 平台。
class FileOpenPlatform final : public fns::kernel::Platform {
   public:
    explicit FileOpenPlatform(std::unique_ptr<fns::kernel::Platform> inner)
        : inner_(std::move(inner)) {}

    fns::kernel::PlatformInfo info() const override { return inner_->info(); }
    fns::kernel::Result<std::unique_ptr<fns::kernel::Window>> create_window(
        const fns::kernel::WindowOptions& options) override {
        return inner_->create_window(options);
    }
    fns::kernel::Result<std::unique_ptr<fns::kernel::WebView>> create_webview(
        fns::kernel::Window& window) override {
        return inner_->create_webview(window);
    }
    int run() override { return inner_->run(); }
    void quit() override { inner_->quit(); }
    void post(std::function<void()> task) override { inner_->post(std::move(task)); }
    bool simulate_webview_crash(fns::kernel::WebView& view) override {
        return inner_->simulate_webview_crash(view);
    }
    fns::kernel::Status install_file_open_handler(
        std::function<void(std::vector<std::string>)> handler) override {
        handler_ = std::move(handler);
        return fns::kernel::Status::Ok;
    }

    void open(std::vector<std::string> paths) {
        if (handler_) {
            handler_(std::move(paths));
        }
    }
    bool has_handler() const { return static_cast<bool>(handler_); }

   private:
    std::unique_ptr<fns::kernel::Platform> inner_;
    std::function<void(std::vector<std::string>)> handler_;
};

// 关闭拦截验证窗口：记录 Runtime 挂上的拦截回调，供测试模拟用户原生关闭。
class CloseGuardWindow final : public fns::kernel::Window {
   public:
    CloseGuardWindow() { open_ = true; }

    void show() override { open_ = true; }
    void hide() override {}
    void close() override { open_ = false; }
    bool is_open() const override { return open_; }
    void set_title(std::string_view title) override { title_ = std::string(title); }
    void set_close_request_handler(std::function<void()> handler) override {
        handler_ = std::move(handler);
    }

    void user_close() {
        if (handler_) {
            handler_();
        }
    }
    bool has_handler() const { return static_cast<bool>(handler_); }
    const std::string& title() const { return title_; }

   private:
    std::function<void()> handler_;
    std::string title_;
    bool open_ = false;
};

// 承载关闭拦截窗口的假平台：窗口自建，其余能力委托给 null 平台。
class CloseGuardPlatform final : public fns::kernel::Platform {
   public:
    explicit CloseGuardPlatform(std::unique_ptr<fns::kernel::Platform> inner)
        : inner_(std::move(inner)) {}

    fns::kernel::PlatformInfo info() const override { return inner_->info(); }
    fns::kernel::Result<std::unique_ptr<fns::kernel::Window>> create_window(
        const fns::kernel::WindowOptions& options) override {
        auto window = std::make_unique<CloseGuardWindow>();
        window->set_title(options.title);
        return std::unique_ptr<fns::kernel::Window>(std::move(window));
    }
    fns::kernel::Result<std::unique_ptr<fns::kernel::WebView>> create_webview(
        fns::kernel::Window& window) override {
        return inner_->create_webview(window);
    }
    int run() override { return inner_->run(); }
    void quit() override { ++quit_calls_; }
    void post(std::function<void()> task) override { inner_->post(std::move(task)); }
    void set_quit_request_handler(std::function<bool()> handler) override {
        quit_handler_ = std::move(handler);
    }

    // 模拟用户 Cmd+Q / 菜单退出：平台把悬置意图交给 Runtime。
    bool user_quit() { return quit_handler_ ? quit_handler_() : false; }
    bool has_quit_handler() const { return static_cast<bool>(quit_handler_); }
    int quit_calls() const { return quit_calls_; }

   private:
    std::unique_ptr<fns::kernel::Platform> inner_;
    std::function<bool()> quit_handler_;
    int quit_calls_ = 0;
};

}  // namespace

int main() {
    using fns::kernel::App;
    using fns::kernel::make_null_platform;
    using fns::kernel::Runtime;

    // Runtime 是组合根：null 平台下窗口与 WebView 均应就绪，并可驱动主循环。
    Runtime runtime(make_config(), make_null_platform());
    // initialize 之前 assets() 也必须可用，窗口/WebView 则应为空。
    CHECK(runtime.assets().load("index.html") == std::nullopt);
    CHECK(runtime.window() == nullptr);
    CHECK(runtime.webview() == nullptr);

    CHECK(runtime.initialize());
    CHECK(runtime.window() != nullptr);
    CHECK(runtime.webview() != nullptr);
    CHECK(runtime.window_count() == 1);

    // 多窗口：追加窗口共享命令/事件，各自拥有 WebView 与 IPC 桥。
    fns::kernel::WindowOptions extra;
    extra.title = "runtime_test_second";
    extra.width = 200;
    extra.height = 150;
    auto* second_window = runtime.create_window(extra);
    CHECK(second_window != nullptr);
    CHECK(runtime.window_count() == 2);
    CHECK(runtime.window_at(1) == second_window);
    CHECK(runtime.webview_at(1) != nullptr);
    CHECK(runtime.window_at(2) == nullptr);
    CHECK(runtime.webview_at(2) == nullptr);

    // 客户区尺寸来自平台；无头后端回落到创建参数。
    const fns::kernel::Extent client = runtime.window()->client_size();
    CHECK(client.width > 0);
    CHECK(client.height > 0);

    // 焦点与层级：null 平台不实现父子/模态，但索引越界与首窗口焦点可判定。
    CHECK(runtime.focus_window(0));
    CHECK(runtime.focus_window(1));
    CHECK(!runtime.focus_window(2));
    CHECK(!runtime.set_window_parent(*runtime.window_at(1), runtime.window_at(0)));
    CHECK(!runtime.set_window_modal(*runtime.window_at(1), true));

    // 导航回调：null 平台在 load_html 成功后应立即回传 success=true。
    bool navigated = false;
    bool nav_success = false;
    runtime.webview()->on_navigation_completed([&](bool success) {
        navigated = true;
        nav_success = success;
    });
    CHECK(runtime.webview()->load_html("<html><body>nav</body></html>"));
    CHECK(navigated);
    CHECK(nav_success);
    // 无头 WebView 不提供拖放开关，应明确返回 false。
    CHECK(!runtime.webview()->set_file_drop_enabled(false));

    CHECK(!runtime.window()->is_open());
    CHECK(runtime.run() == 0);
    CHECK(runtime.window()->is_open());

    // 访问器返回稳定引用，可在 initialize 之后随意取用。
    CHECK(&runtime.commands() == &runtime.commands());
    CHECK(&runtime.events() == &runtime.events());
    CHECK(&runtime.security() == &runtime.security());
    CHECK(runtime.assets().load("index.html") == std::nullopt);
    CHECK(runtime.platform().info().supported);

    runtime.quit();

    // 崩溃隔离与自动重启：模拟渲染进程崩溃后重建 WebView 并重载导航目标。
    {
        Runtime runner(make_config(), make_null_platform());
        CHECK(runner.initialize());

        unsigned crashes = 0;
        const auto subscription =
            runner.events().subscribe("webview.crashed", [&](std::string_view payload) {
                ++crashes;
                CHECK(payload == "0");
            });

        CHECK(runner.platform().simulate_webview_crash(*runner.webview()));
        CHECK(crashes == 1);
        CHECK(runner.webview_restart_count(0) == 1);
        CHECK(runner.webview() != nullptr);
        CHECK(runner.ipc() != nullptr);

        // 重建后的 WebView 仍需重新接线崩溃回调。
        CHECK(runner.platform().simulate_webview_crash(*runner.webview()));
        CHECK(runner.webview_restart_count(0) == 2);

        // 达到上限后停止自动重建，但事件仍会发布。
        CHECK(runner.platform().simulate_webview_crash(*runner.webview()));
        CHECK(runner.webview_restart_count(0) == 3);
        CHECK(runner.platform().simulate_webview_crash(*runner.webview()));
        CHECK(runner.webview_restart_count(0) == 3);
        CHECK(crashes == 4);
        CHECK(!runner.restart_webview(0));
        CHECK(!runner.restart_webview(9));
        CHECK(runner.webview_restart_count(9) == 0);
        runner.events().unsubscribe(subscription);
    }

    // 严格模式：即使入口是回环开发地址也保持生产 CSP。
    {
        fns::kernel::RuntimeConfig config = make_config();
        config.strict_csp = true;
        config.start_url = "http://127.0.0.1:5173/";
        Runtime strict_runner(config, make_null_platform());
        CHECK(strict_runner.initialize());
        CHECK(strict_runner.content_security_policy() == fns::kernel::kDefaultCsp);
    }

    // 关闭自动重启时只上报事件；手动重建接口仍然可用。
    {
        fns::kernel::RuntimeConfig config = make_config();
        config.webview_auto_restart = false;
        Runtime no_restart(config, make_null_platform());
        CHECK(no_restart.initialize());
        CHECK(no_restart.platform().simulate_webview_crash(*no_restart.webview()));
        CHECK(no_restart.webview_restart_count(0) == 0);
        CHECK(no_restart.restart_webview(0));
        CHECK(no_restart.webview_restart_count(0) == 1);
    }

    // 外部 connect-src 白名单：只追加到 connect-src，非法项被忽略。
    {
        fns::kernel::RuntimeConfig config = make_config();
        config.allowed_connect_origins = {"https://api.example.com", "https://bad/path", "*"};
        Runtime guarded(config, make_null_platform());
        CHECK(guarded.initialize());
        const std::string_view policy = guarded.content_security_policy();
        CHECK(policy.find("connect-src 'self' https://api.example.com") != std::string_view::npos);
        CHECK(policy.find("default-src 'self'") != std::string_view::npos);
        CHECK(policy.find("https://bad/path") == std::string_view::npos);
    }

    // 单实例：首个实例取得主导权并监听，第二个实例转发命令行后不再创建窗口。
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string id = "fns-si-rt-" + std::to_string(stamp);

        fns::kernel::RuntimeConfig primary_config = make_config();
        primary_config.single_instance_id = id;
        primary_config.deep_link_scheme = "fenestra";
        Runtime primary(primary_config, make_null_platform());

        std::mutex mutex;
        std::condition_variable cv;
        std::string opened;
        std::string forwarded_args;
        bool got_link = false;
        bool got_forward = false;
        const auto link_sub =
            primary.events().subscribe("deep_link.opened", [&](std::string_view payload) {
                std::lock_guard<std::mutex> lock(mutex);
                opened = std::string(payload);
                got_link = true;
                cv.notify_all();
            });
        const auto forward_sub =
            primary.events().subscribe("instance.forwarded", [&](std::string_view payload) {
                std::lock_guard<std::mutex> lock(mutex);
                forwarded_args = std::string(payload);
                got_forward = true;
                cv.notify_all();
            });

        CHECK(primary.claim_instance() == fns::kernel::InstanceState::Primary);
        CHECK(primary.initialize());
        CHECK(primary.instance_state() == fns::kernel::InstanceState::Primary);
        // 无头平台没有平台原生深链接推送。
        CHECK(primary.enable_deep_link_events() == fns::kernel::Status::NotSupported);

        fns::kernel::RuntimeConfig secondary_config = make_config();
        secondary_config.single_instance_id = id;
        secondary_config.deep_link_scheme = "fenestra";
        secondary_config.startup_args = {"fenestra://open/file?x=1", "--flag"};
        Runtime secondary(secondary_config, make_null_platform());
        CHECK(secondary.claim_instance() == fns::kernel::InstanceState::Secondary);
        CHECK(!secondary.initialize());
        CHECK(secondary.instance_state() == fns::kernel::InstanceState::Secondary);

        {
            std::unique_lock<std::mutex> lock(mutex);
            CHECK(cv.wait_for(lock, std::chrono::seconds(5),
                              [&] { return got_link && got_forward; }));
        }
        CHECK(opened == "fenestra://open/file?x=1");
        CHECK(forwarded_args.find("fenestra://open/file?x=1") != std::string::npos);
        CHECK(forwarded_args.find("--flag") != std::string::npos);

        primary.events().unsubscribe(link_sub);
        primary.events().unsubscribe(forward_sub);
    }

    // 文件打开事件：启动早期缓冲，前端就绪后 take 补齐；取走后只走 file.opened。
    {
        auto platform = std::make_unique<FileOpenPlatform>(make_null_platform());
        auto* raw = platform.get();
        Runtime app(make_config(), std::move(platform));

        std::mutex mutex;
        std::vector<std::string> events;
        const auto sub = app.events().subscribe("file.opened", [&](std::string_view payload) {
            std::lock_guard<std::mutex> lock(mutex);
            events.emplace_back(payload);
        });

        CHECK(app.enable_file_open_events() == fns::kernel::Status::Ok);
        CHECK(raw->has_handler());
        // 页面尚未就绪时打开：进入待处理队列，同时发布事件。
        raw->open({"/tmp/mdpad-a.md"});
        CHECK(app.initialize());

        const auto pending = app.take_pending_documents();
        CHECK(pending.size() == 1);
        CHECK(!pending.empty() && pending.front() == "/tmp/mdpad-a.md");

        raw->open({"/tmp/mdpad-b.md", "/tmp/mdpad-c.md"});
        CHECK(app.take_pending_documents().empty());
        {
            std::lock_guard<std::mutex> lock(mutex);
            CHECK(events.size() == 2);
            CHECK(events[0].find("/tmp/mdpad-a.md") != std::string::npos);
            CHECK(events[1].find("/tmp/mdpad-b.md") != std::string::npos);
            CHECK(events[1].find("/tmp/mdpad-c.md") != std::string::npos);
        }
        app.events().unsubscribe(sub);
    }

    // 无头平台没有平台原生文件打开推送；待处理队列为空。
    {
        Runtime plain(make_config(), make_null_platform());
        CHECK(plain.enable_file_open_events() == fns::kernel::Status::NotSupported);
        CHECK(plain.take_pending_documents().empty());
    }

    // 未配置单实例时为 Disabled，不影响正常初始化。
    {
        Runtime plain(make_config(), make_null_platform());
        CHECK(plain.claim_instance() == fns::kernel::InstanceState::Disabled);
        CHECK(plain.initialize());
        CHECK(plain.instance_state() == fns::kernel::InstanceState::Disabled);
    }

    // 平台缺失时初始化失败，且 run 返回非零。
    {
        Runtime broken(make_config(), nullptr);
        CHECK(!broken.initialize());
        CHECK(broken.run() == 1);
        CHECK(broken.window() == nullptr);
    }

    // 关闭拦截（狗粮 #19）：用户原生关闭发布 window.close_requested 并悬置；
    // 确认经内置命令 window.close 放行（capability 拒绝走 Forbidden）。
    {
        auto platform = std::make_unique<CloseGuardPlatform>(make_null_platform());
        Runtime app(make_config(), std::move(platform));

        int requests = 0;
        std::string payload;
        const auto sub =
            app.events().subscribe("window.close_requested", [&](std::string_view received) {
                ++requests;
                payload = std::string(received);
            });

        CHECK(app.initialize());
        auto* guard = static_cast<CloseGuardWindow*>(app.window());
        CHECK(guard != nullptr);
        CHECK(guard->has_handler());

        // 用户关闭：事件发布且窗口保持打开（悬置）。
        guard->user_close();
        CHECK(requests == 1);
        CHECK(payload == "{\"index\":0}");
        CHECK(app.window()->is_open());

        // 未放行 capability 时前端调用会被桥接层拒绝；注册表层面命令可达。
        CHECK(!app.security().is_allowed("window.close"));
        const auto denied = app.commands().invoke("window.close", "{}");
        CHECK(denied.has_value());
        CHECK(!app.window()->is_open());

        // 多窗口：payload 与 index 对应，window.close 按索引关闭（窗口 0
        // 已在上一步确认关闭，仅验证索引 1 的悬置与放行）。
        fns::kernel::WindowOptions second_options;
        second_options.title = "runtime_test_second";
        auto* second = app.create_window(second_options);
        CHECK(second != nullptr);
        static_cast<CloseGuardWindow*>(app.window_at(1))->user_close();
        CHECK(requests == 2);
        CHECK(payload == "{\"index\":1}");
        CHECK(app.window_at(1)->is_open());
        app.security().allow("window.close");
        const auto closed = app.commands().invoke("window.close", "{\"index\":1}");
        CHECK(closed.has_value());
        CHECK(!app.window_at(1)->is_open());
        CHECK(!app.window_at(0)->is_open());

        // 越界索引返回 InvalidArgument（错误信封 code）。
        const auto bad = app.commands().invoke("window.close", "{\"index\":9}");
        CHECK(!bad.has_value());
        CHECK(bad.error().code == fns::kernel::Status::InvalidArgument);
        app.events().unsubscribe(sub);
    }

    // 应用退出拦截：默认不 arm（保持 Cmd+Q 直接退出）；显式开启后发布
    // app.quit_requested 并悬置，确认经内置命令 app.quit 放行。
    {
        auto platform = std::make_unique<CloseGuardPlatform>(make_null_platform());
        auto* raw = platform.get();
        Runtime app(make_config(), std::move(platform));
        CHECK(app.initialize());
        CHECK(!raw->has_quit_handler());
    }
    {
        auto platform = std::make_unique<CloseGuardPlatform>(make_null_platform());
        auto* raw = platform.get();
        fns::kernel::RuntimeConfig config = make_config();
        config.intercept_app_quit = true;
        Runtime app(config, std::move(platform));

        int requests = 0;
        const auto sub = app.events().subscribe("app.quit_requested",
                                                [&](std::string_view received) {
                                                    ++requests;
                                                    CHECK(received == "{}");
                                                });

        CHECK(app.initialize());
        CHECK(raw->has_quit_handler());

        // 用户退出：事件发布且进程未退出（悬置等待确认）。
        raw->user_quit();
        CHECK(requests == 1);
        CHECK(raw->quit_calls() == 0);

        // 确认放行：内置命令 app.quit 走 Runtime::quit -> Platform::quit。
        CHECK(!app.security().is_allowed("app.quit"));
        const auto allowed = app.commands().invoke("app.quit", "{}");
        CHECK(allowed.has_value());
        CHECK(raw->quit_calls() == 1);
        app.events().unsubscribe(sub);
    }

    // 关于页动作：框架按 id 分发，语义由应用回调决定；内置关于页可直接调用。
    {
        auto config = make_config();
        bool fired = false;
        config.about.extensions.actions = {
            {"test.action", "测试动作", "", [&fired] { fired = true; }},
        };
        Runtime app(config, make_null_platform());
        CHECK(app.initialize());
        CHECK(app.security().is_allowed("about.action"));
        const auto result =
            app.commands().invoke("about.action", "{\"id\":\"test.action\"}");
        CHECK(result.has_value());
        CHECK(fired);
        const auto missing =
            app.commands().invoke("about.action", "{\"id\":\"missing\"}");
        CHECK(!missing.has_value());
    }

    // App 只做薄转发，行为应与 Runtime 一致。
    {
        App app(make_config(), make_null_platform());
        CHECK(app.initialize());
        CHECK(app.run() == 0);
        CHECK(&app.commands() == &app.commands());
        CHECK(&app.events() == &app.events());
        CHECK(&app.security() == &app.security());
        CHECK(app.assets().load("index.html") == std::nullopt);
    }

    std::printf("runtime_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
