// 回归（狗粮 #16）：instance.forwarded / deep_link.opened 必须经 IPC 事件帧回传，
// 前端 window.__fns.onEvent 才能订阅到。
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "async_ipc_test_util.h"
#include "frame_test_util.h"
#include "fns/kernel/platform.h"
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

using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::RuntimeConfig;
using fns::kernel::Status;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;

class FakePlatform final : public Platform {
   public:
    class FakeWindow final : public Window {
       public:
        void show() override { open_ = true; }
        void hide() override { open_ = false; }
        void close() override { open_ = false; }
        bool is_open() const override { return open_; }
        void set_title(std::string_view) override {}
        void focus() override {
            if (focus_handler_) focus_handler_();
        }
        void set_focus_handler(std::function<void()> handler) override {
            focus_handler_ = std::move(handler);
        }
        void set_close_request_handler(std::function<void()> handler) override {
            close_handler_ = std::move(handler);
        }
        void user_close() {
            if (close_handler_) close_handler_();
        }

       private:
        bool open_ = false;
        std::function<void()> focus_handler_;
        std::function<void()> close_handler_;
    };

    PlatformInfo info() const override { return {"fake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        return std::make_unique<FakeWindow>();
    }
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        auto view = std::make_unique<fns::test::FakeWebView>();
        webviews_.push_back(view.get());
        webview_ = view.get();
        return view;
    }
    int run() override { return 0; }
    void quit() override {}
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }
    Status install_deep_link_handler(std::string_view,
                                     std::function<void(std::string_view)> handler) override {
        deep_link_ = std::move(handler);
        return Status::Ok;
    }

    void fire_deep_link(std::string_view url) {
        if (deep_link_) {
            deep_link_(url);
        }
    }
    fns::test::FakeWebView* webview() const { return webview_; }
    fns::test::FakeWebView* webview(std::size_t index) const {
        return index < webviews_.size() ? webviews_[index] : nullptr;
    }

   private:
    std::function<void(std::string_view)> deep_link_;
    fns::test::FakeWebView* webview_ = nullptr;
    std::vector<fns::test::FakeWebView*> webviews_;
};

// 统计页面已收到的指定主题事件帧（即前端 onEvent 的输入）。
std::size_t event_count(fns::test::FakeWebView& view, std::string_view topic) {
    std::size_t count = 0;
    for (const std::string& text : view.frames()) {
        auto decoded = fns::test::decode_text(text);
        if (decoded && decoded->type == fns::ipc::FrameType::Event && decoded->method == topic) {
            ++count;
        }
    }
    return count;
}

bool wait_for_events(fns::test::FakeWebView& view, std::string_view topic, std::size_t count) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        if (event_count(view, topic) >= count) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return event_count(view, topic) >= count;
}

std::string unique_instance_id() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return "fns-events-" + std::to_string(stamp);
}

}  // namespace

int main() {
    const std::string instance_id = unique_instance_id();

    auto platform = std::make_unique<FakePlatform>();
    FakePlatform* raw_platform = platform.get();
    RuntimeConfig config;
    config.start_url = "app://localhost/index.html";
    config.single_instance_id = instance_id;
    config.deep_link_scheme = "fenestra";
    fns::kernel::Runtime primary(std::move(config), std::move(platform));
    CHECK(primary.initialize());
    CHECK(raw_platform->webview() != nullptr);
    CHECK(primary.enable_deep_link_events() == Status::Ok);

    // 运行期深链接：EventBus 订阅者与前端事件帧都应收到。
    raw_platform->fire_deep_link("fenestra://open/first");
    CHECK(wait_for_events(*raw_platform->webview(), "deep_link.opened", 1));

    // 第二实例转发命令行：首实例必须同时回传 instance.forwarded 与转发参数里的深链接。
    {
        auto secondary_platform = std::make_unique<FakePlatform>();
        RuntimeConfig secondary_config;
        secondary_config.start_url = "app://localhost/index.html";
        secondary_config.single_instance_id = instance_id;
        secondary_config.deep_link_scheme = "fenestra";
        secondary_config.startup_args = {"fenestra://open/second"};
        fns::kernel::Runtime secondary(std::move(secondary_config), std::move(secondary_platform));

        CHECK(!secondary.initialize());
        CHECK(secondary.instance_state() == fns::kernel::InstanceState::Secondary);
    }

    CHECK(wait_for_events(*raw_platform->webview(), "instance.forwarded", 1));
    CHECK(wait_for_events(*raw_platform->webview(), "deep_link.opened", 2));

    // 多窗口：每个桥知道自己的 index；外部 argv 只到活动窗口；关闭请求与
    // 省略 index 的 close/set_dirty 都作用于调用方窗口。
    auto* second_window = primary.create_window(WindowOptions{});
    CHECK(second_window != nullptr);
    CHECK(primary.window_count() == 2);
    primary.window()->show();
    second_window->show();
    auto* view0 = raw_platform->webview(0);
    auto* view1 = raw_platform->webview(1);
    CHECK(view0 != nullptr && view1 != nullptr);
    const auto before0 = view0->focus_count();
    const auto before1 = view1->focus_count();
    CHECK(primary.focus_window(1));
    // 只把键盘焦点交给活动窗口自己的 WebView，不对其他窗口抢焦点。
    CHECK(view1->focus_count() > before1);
    CHECK(view0->focus_count() == before0);

    // self_info 是公开只读命令，无需授权；另外两个窗口命令需要显式 allow。
    primary.security().allow("window.set_dirty");
    primary.security().allow("window.close");
    view1->fire_message(fns::test::invoke_text(100, "window.self_info", "{}"));
    const auto self1 = fns::test::frame_with(*view1, 100);
    CHECK(self1 && self1->type == fns::ipc::FrameType::Response);
    CHECK(self1 && self1->payload == "{\"index\":1}");

    view1->fire_message(fns::test::invoke_text(101, "window.set_dirty", "{\"dirty\":true}"));
    CHECK(fns::test::frame_with(*view1, 101));
    CHECK(primary.window_dirty(1));
    CHECK(!primary.window_dirty(0));
    view0->fire_message(
        fns::test::invoke_text(102, "window.set_dirty", "{\"index\":1,\"dirty\":false}"));
    CHECK(fns::test::frame_with(*view0, 102));
    CHECK(!primary.window_dirty(1));

    {
        auto secondary_platform = std::make_unique<FakePlatform>();
        RuntimeConfig secondary_config;
        secondary_config.start_url = "app://localhost/index.html";
        secondary_config.single_instance_id = instance_id;
        secondary_config.startup_args = {"/tmp/second-window.md"};
        fns::kernel::Runtime secondary(std::move(secondary_config), std::move(secondary_platform));
        CHECK(!secondary.initialize());
        CHECK(secondary.instance_state() == fns::kernel::InstanceState::Secondary);
    }
    CHECK(wait_for_events(*view1, "instance.forwarded", 1));
    CHECK(event_count(*view0, "instance.forwarded") == 1);
    CHECK(event_count(*view0, "file.opened") == 0);
    CHECK(event_count(*view1, "file.opened") == 0);

    static_cast<FakePlatform::FakeWindow*>(second_window)->user_close();
    CHECK(event_count(*view1, "window.close_requested") == 1);
    CHECK(event_count(*view0, "window.close_requested") == 0);
    CHECK(second_window->is_open());

    view1->fire_message(fns::test::invoke_text(103, "window.close", "{}"));
    const auto close1 = fns::test::frame_with(*view1, 103);
    CHECK(close1 && close1->type == fns::ipc::FrameType::Response);
    CHECK(!second_window->is_open());
    CHECK(primary.window()->is_open());

    if (g_failures != 0) {
        std::fprintf(stderr, "event_forwarding_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("event_forwarding_test: ALL PASS\n");
    return 0;
}
