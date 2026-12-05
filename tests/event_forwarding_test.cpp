// 回归（狗粮 #16）：instance.forwarded / deep_link.opened 必须经 IPC 事件帧回传，
// 前端 window.__fns.onEvent 才能订阅到。
#include <chrono>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "async_ipc_test_util.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "frame_test_util.h"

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
    FakePlatform() : main_thread_(std::this_thread::get_id()) {}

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
    // 真实平台契约：post 可能在非 UI 线程（single-instance 监听线程）被调，任务
    // 必须经队列在 UI 线程执行；内联执行会让 instance.forwarded 与派生事件在
    // 监听线程逐帧追加，主线程 wait 屏障只能看到前缀（CI flake 根因）。
    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        if (std::this_thread::get_id() == main_thread_) {
            task();
            return;
        }
        std::lock_guard<std::mutex> lock(tasks_mutex_);
        tasks_.push_back(std::move(task));
    }
    // 在 UI 线程（测试主线程）抽干跨线程队列，等价真实平台 run() 的任务泵。
    void drain() {
        for (;;) {
            std::function<void()> task;
            {
                std::lock_guard<std::mutex> lock(tasks_mutex_);
                if (tasks_.empty()) {
                    return;
                }
                task = std::move(tasks_.front());
                tasks_.pop_front();
            }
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
    std::thread::id main_thread_;
    std::mutex tasks_mutex_;
    std::deque<std::function<void()>> tasks_;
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

bool wait_for_events(FakePlatform& platform, fns::test::FakeWebView& view, std::string_view topic,
                     std::size_t count) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        platform.drain();
        if (event_count(view, topic) >= count) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    platform.drain();
    return event_count(view, topic) >= count;
}

std::string unique_instance_id() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return "fns-events-" + std::to_string(stamp);
}

// 收集页面收到的指定主题事件帧 payload（前端 onEvent 的实际内容）。
std::vector<std::string> event_payloads(fns::test::FakeWebView& view, std::string_view topic) {
    std::vector<std::string> out;
    for (const std::string& text : view.frames()) {
        auto decoded = fns::test::decode_text(text);
        if (decoded && decoded->type == fns::ipc::FrameType::Event && decoded->method == topic) {
            out.push_back(decoded->payload);
        }
    }
    return out;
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
    CHECK(wait_for_events(*raw_platform, *raw_platform->webview(), "deep_link.opened", 1));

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

    CHECK(wait_for_events(*raw_platform, *raw_platform->webview(), "instance.forwarded", 1));
    CHECK(wait_for_events(*raw_platform, *raw_platform->webview(), "deep_link.opened", 2));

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
    // 只读观测点初始态：无焦点回调、无 focus_window 时为槽位 0。
    CHECK(primary.active_window_index() == 0);
    const auto before0 = view0->focus_count();
    const auto before1 = view1->focus_count();
    CHECK(primary.focus_window(1));
    // 正向锚：focus_window 与焦点回调写同一判据字段；双窗皆开时观测点即投递目标。
    CHECK(primary.active_window_index() == 1);
    // 只把键盘焦点交给活动窗口自己的 WebView，不对其他窗口抢焦点。
    CHECK(view1->focus_count() > before1);
    CHECK(view0->focus_count() == before0);

    // A-2 行为变更：运行期深链接由"广播 + focus_window(0)"改为"定向最近聚焦一份"。
    // 此刻 active=window1，深链接只到 view1，view0 不再收到（原广播会两份都到）。
    const auto dl_before0 = event_count(*view0, "deep_link.opened");
    const auto dl_before1 = event_count(*view1, "deep_link.opened");
    raw_platform->fire_deep_link("fenestra://targeted-only");
    CHECK(wait_for_events(*raw_platform, *view1, "deep_link.opened", dl_before1 + 1));
    CHECK(event_count(*view0, "deep_link.opened") == dl_before0);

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
    CHECK(wait_for_events(*raw_platform, *view1, "instance.forwarded", 1));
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

    // 观测点原始读数 ≠ 投递实判据：活动槽关闭后原始读数仍留 1（墓碑不回填），
    // 转发按「回退最近创建的打开槽」投递到 0；activate_on_forward 默认开，
    // 回退目标随即接管活动记录（读数回到 0）。
    CHECK(primary.active_window_index() == 1);
    const auto dl_after_close0 = event_count(*view0, "deep_link.opened");
    const auto dl_after_close1 = event_count(*view1, "deep_link.opened");
    {
        auto p = std::make_unique<FakePlatform>();
        RuntimeConfig c;
        c.start_url = "app://localhost/index.html";
        c.single_instance_id = instance_id;
        c.deep_link_scheme = "fenestra";
        c.startup_args = {"fenestra://after-close"};
        fns::kernel::Runtime sec(std::move(c), std::move(p));
        CHECK(!sec.initialize());
        CHECK(sec.instance_state() == fns::kernel::InstanceState::Secondary);
    }
    CHECK(wait_for_events(*raw_platform, *view0, "deep_link.opened", dl_after_close0 + 1));
    // view1 桥已随槽位拆除：同主题帧不再出现在其残余帧里（墓碑不复活）。
    CHECK(event_count(*view1, "deep_link.opened") == dl_after_close1);
    CHECK(primary.active_window_index() == 0);

    // A-4 / A-3：classify 意图识别 + pending 泛化（独立主实例，openable_extensions 含 md）。
    {
        const std::string id_b = unique_instance_id();
        auto platform_b = std::make_unique<FakePlatform>();
        FakePlatform* raw_b = platform_b.get();
        RuntimeConfig config_b;
        config_b.start_url = "app://localhost/index.html";
        config_b.single_instance_id = id_b;
        config_b.deep_link_scheme = "fenestra";
        config_b.openable_extensions = {"md", ".MD"};  // 大小写/点归一后去重
        fns::kernel::Runtime primary_b(std::move(config_b), std::move(platform_b));
        CHECK(primary_b.initialize());
        auto* view_b = raw_b->webview();
        CHECK(view_b != nullptr);

        // 二次实例转发混合参数：深链接 + 绝对 md + 非匹配扩展名 txt + 相对 md。
        {
            auto p2 = std::make_unique<FakePlatform>();
            RuntimeConfig c2;
            c2.start_url = "app://localhost/index.html";
            c2.single_instance_id = id_b;
            c2.deep_link_scheme = "fenestra";
            c2.openable_extensions = {"md"};
            c2.startup_args = {"fenestra://doc/x", "/docs/a.md", "/docs/notes.txt", "relative.md"};
            fns::kernel::Runtime secondary_b(std::move(c2), std::move(p2));
            CHECK(!secondary_b.initialize());
            CHECK(secondary_b.instance_state() == fns::kernel::InstanceState::Secondary);
        }
        // instance.forwarded：原始批仍恰一次，含全部四参数（相对/非匹配也保留）。
        CHECK(wait_for_events(*raw_b, *view_b, "instance.forwarded", 1));
        const auto forwarded = event_payloads(*view_b, "instance.forwarded");
        CHECK(forwarded.size() == 1 && forwarded[0].find("relative.md") != std::string::npos);
        // deep_link.opened：scheme 命中，定向一份，payload 为原始 URL 裸串。
        const auto dl = event_payloads(*view_b, "deep_link.opened");
        CHECK(dl.size() == 1 && dl[0] == "fenestra://doc/x");
        // file.opened：仅绝对路径 a.md 被识别；notes.txt（扩展名不符）与
        // relative.md（非绝对）不含。
        const auto fo = event_payloads(*view_b, "file.opened");
        CHECK(fo.size() == 1 && fo[0].find("a.md") != std::string::npos &&
              fo[0].find("notes.txt") == std::string::npos &&
              fo[0].find("relative.md") == std::string::npos);

        // A-3：页面就绪前，三类事件都已入缓冲；take 后各自置 drained。
        auto pending = primary_b.take_pending_external_events();
        int n_dl = 0, n_fo = 0, n_fwd = 0;
        for (const auto& ev : pending) {
            if (ev.kind == fns::kernel::ExternalEventKind::DeepLink) {
                ++n_dl;
            } else if (ev.kind == fns::kernel::ExternalEventKind::FileOpen) {
                ++n_fo;
            } else if (ev.kind == fns::kernel::ExternalEventKind::ArgvForward) {
                ++n_fwd;
            }
        }
        CHECK(n_dl == 1 && n_fo == 1 && n_fwd == 1);

        // drained 后同类别：再转发 → file.opened 帧仍实时到达，但 pending 不再缓冲（读后即清）。
        {
            auto p3 = std::make_unique<FakePlatform>();
            RuntimeConfig c3;
            c3.start_url = "app://localhost/index.html";
            c3.single_instance_id = id_b;
            c3.deep_link_scheme = "fenestra";
            c3.openable_extensions = {"md"};
            c3.startup_args = {"/docs/c.md"};
            fns::kernel::Runtime secondary_c(std::move(c3), std::move(p3));
            CHECK(!secondary_c.initialize());
        }
        CHECK(wait_for_events(*raw_b, *view_b, "file.opened", 2));
        auto pending_after =
            primary_b.take_pending_external_events(fns::kernel::ExternalEventKind::FileOpen);
        CHECK(pending_after.empty());
    }

    // A-3：pending 每 kind 上限 32，溢出丢最旧且告警（独立实例，从不 take 直到断言）。
    {
        const std::string id_c = unique_instance_id();
        auto platform_c = std::make_unique<FakePlatform>();
        FakePlatform* raw_c = platform_c.get();
        RuntimeConfig config_c;
        config_c.start_url = "app://localhost/index.html";
        config_c.single_instance_id = id_c;
        config_c.deep_link_scheme = "fenestra";
        fns::kernel::Runtime primary_c(std::move(config_c), std::move(platform_c));
        CHECK(primary_c.initialize());
        CHECK(primary_c.enable_deep_link_events() == Status::Ok);
        for (std::size_t i = 0; i < fns::kernel::kExternalPendingCapPerKind + 3; ++i) {
            raw_c->fire_deep_link("fenestra://cap/" + std::to_string(i));
        }
        auto capped =
            primary_c.take_pending_external_events(fns::kernel::ExternalEventKind::DeepLink);
        CHECK(capped.size() == fns::kernel::kExternalPendingCapPerKind);
        // 保留最后 32 条：最旧 0/1/2 被丢，队首为 cap/3，队尾为 cap/34。
        CHECK(!capped.empty() && capped.front().payload.size() == 1 &&
              capped.front().payload[0] == "fenestra://cap/3");
        CHECK(!capped.empty() && !capped.back().payload.empty() &&
              capped.back().payload[0] == "fenestra://cap/34");
    }

    // A-3 跨线程：模拟 native 回调线程持续投递与主线程 take 并发——
    // 无撕裂（payload 完整）、无超记账；本文件另跑 ASan/TSan 手一轮（惯例同 updater 流式测试）。
    {
        const std::string id_d = unique_instance_id();
        auto platform_d = std::make_unique<FakePlatform>();
        FakePlatform* raw_d = platform_d.get();
        RuntimeConfig config_d;
        config_d.start_url = "app://localhost/index.html";
        config_d.single_instance_id = id_d;
        config_d.deep_link_scheme = "fenestra";
        config_d.activate_on_forward = false;  // 回调线程不抢焦点，聚焦缓冲本身。
        fns::kernel::Runtime primary_d(std::move(config_d), std::move(platform_d));
        CHECK(primary_d.initialize());
        CHECK(primary_d.enable_deep_link_events() == Status::Ok);

        std::size_t taken = 0;
        std::vector<std::string> seen;
        std::thread producer([&] {
            for (std::size_t i = 0; i < 400; ++i) {
                raw_d->fire_deep_link("fenestra://race/" + std::to_string(i));
            }
        });
        for (int round = 0; round < 50; ++round) {
            for (auto& event :
                 primary_d.take_pending_external_events(fns::kernel::ExternalEventKind::DeepLink)) {
                ++taken;
                for (std::string& url : event.payload) {
                    seen.push_back(std::move(url));
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        producer.join();
        for (auto& event :
             primary_d.take_pending_external_events(fns::kernel::ExternalEventKind::DeepLink)) {
            ++taken;
            for (std::string& url : event.payload) {
                seen.push_back(std::move(url));
            }
        }
        CHECK(taken <= 400);
        CHECK(!seen.empty());
        bool intact = true;
        for (const std::string& url : seen) {
            if (url.rfind("fenestra://race/", 0) != 0) {
                intact = false;
            }
        }
        CHECK(intact);
    }

    if (g_failures != 0) {
        std::fprintf(stderr, "event_forwarding_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("event_forwarding_test: ALL PASS\n");
    return 0;
}
