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

       private:
        bool open_ = false;
    };

    PlatformInfo info() const override { return {"fake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        return std::make_unique<FakeWindow>();
    }
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        auto view = std::make_unique<fns::test::FakeWebView>();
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

   private:
    std::function<void(std::string_view)> deep_link_;
    fns::test::FakeWebView* webview_ = nullptr;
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

    if (g_failures != 0) {
        std::fprintf(stderr, "event_forwarding_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("event_forwarding_test: ALL PASS\n");
    return 0;
}
