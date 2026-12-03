// 关闭/退出拦截检查（从 runtime_test.cpp 拆出以满足 500 行闸门）：
// window.close_requested 悬置与放行、app.quit_requested 拦截与确认退出。
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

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
    using fns::kernel::make_null_platform;
    using fns::kernel::Runtime;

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
        const auto sub =
            app.events().subscribe("app.quit_requested", [&](std::string_view received) {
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

    std::printf("runtime_close_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}  // main
