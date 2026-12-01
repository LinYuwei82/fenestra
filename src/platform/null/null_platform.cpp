#include <memory>
#include <string>
#include <utility>

#include "fns/kernel/platform.h"

namespace fns::kernel {
namespace {

// 无头窗口：仅维护打开状态，供测试与生命周期验证使用。
class NullWindow final : public Window {
   public:
    explicit NullWindow(WindowOptions options) : options_(std::move(options)) {}

    void show() override { open_ = true; }
    void hide() override {}
    void close() override { open_ = false; }
    bool is_open() const override { return open_; }
    void set_title(std::string_view title) override { options_.title = std::string(title); }
    Extent client_size() const override { return Extent{options_.width, options_.height}; }

   private:
    WindowOptions options_;
    bool open_ = false;
};

// 无头 WebView：加载调用直接成功，不执行任何脚本。
class NullWebView final : public WebView {
   public:
    bool load_url(std::string_view) override {
        notify_navigation();
        return true;
    }
    bool load_html(std::string_view) override {
        notify_navigation();
        return true;
    }
    void eval(std::string_view) override {}
    void resize(int, int) override {}
    void on_navigation_completed(NavigationCallback callback) override {
        nav_cb_ = std::move(callback);
    }
    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }
    void on_crashed(CrashCallback callback) override { crash_cb_ = std::move(callback); }
    // 无头后端没有真实引擎，发往页面的消息无处可去。
    void post_text(std::string_view) override {}
    // 无头后端不提供自定义协议，资源绑定视为无操作。
    void set_asset_provider(const AssetProvider*) override {}

    // 供平台层模拟渲染进程崩溃；复制回调后由调用方在 WebView 之外触发，
    // 这样回调内的销毁不会发生在成员函数栈帧中。
    CrashCallback crash_callback() const { return crash_cb_; }

   private:
    // 无头后端没有真实引擎，加载成功即视为导航完成。
    void notify_navigation() {
        if (nav_cb_) {
            nav_cb_(true);
        }
    }

    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
    CrashCallback crash_cb_;
};

class NullPlatform final : public Platform {
   public:
    PlatformInfo info() const override { return {"null", "none", true}; }

    Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) override {
        return std::make_unique<NullWindow>(options);
    }

    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::make_unique<NullWebView>();
    }

    int run() override { return 0; }
    void quit() override {}

    // 无头平台没有事件循环，投递任务就地执行，便于测试同步验证。
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }

    // 模拟渲染进程崩溃：先取出回调，再在 WebView 之外调用，
    // 允许回调同步重建并销毁该 WebView。
    bool simulate_webview_crash(WebView& view) override {
        auto* null_view = dynamic_cast<NullWebView*>(&view);
        if (null_view == nullptr) {
            return false;
        }
        const CrashCallback callback = null_view->crash_callback();
        if (!callback) {
            return false;
        }
        callback();
        return true;
    }
};

}  // namespace

std::unique_ptr<Platform> make_null_platform() { return std::make_unique<NullPlatform>(); }

}  // namespace fns::kernel
