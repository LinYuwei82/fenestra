// 全局快捷键内核契约测试（#8 WP1）：FakePlatform 记录调用序，验证注册/替换/
// 冲突透传/注销幂等、命令面（hotkey.register|unregister|list）、命中派发
// （回调 + hotkey.pressed 各恰一次）与生命周期纪律；LoopPlatform 用例守住
// 裁决点 A②（原生线程命中必须 post 回 UI 线程）——摘掉 runtime_hotkey.cpp
// 派发闭包里的 platform().post 收口，本文件线程断言必红（变异必红锚点）。
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/event.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::CommandResult;
using fns::kernel::ExecOn;
using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::Status;
using fns::kernel::SubscriptionId;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;

RuntimeConfig make_config() {
    RuntimeConfig config;
    config.window.title = "hotkey_test";
    config.start_url = "about:blank";
    return config;
}

// 记录调用序列的假平台：post 就地执行；hotkey 三方法全量落账。
// 账本放进程级静态，Runtime 析构后仍可校验析构注销顺序。
class RecordingPlatform final : public Platform {
   public:
    PlatformInfo info() const override { return {"fake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        return std::unexpected(Status::NotSupported);
    }
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::unexpected(Status::NotSupported);
    }
    int run() override { return 0; }
    void quit() override {}
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }

    bool hotkey_supported() const override { return supported; }
    Status register_hotkey(std::string_view id, std::string_view combo,
                           std::function<void()> on_hit) override {
        log.push_back("reg:" + std::string(id) + ":" + std::string(combo));
        if (next_status != Status::Ok) {
            const Status forced = next_status;
            next_status = Status::Ok;
            return forced;
        }
        callbacks[std::string(id)] = std::move(on_hit);
        return Status::Ok;
    }
    bool unregister_hotkey(std::string_view id) override {
        log.push_back("unreg:" + std::string(id));
        return callbacks.erase(std::string(id)) > 0;
    }

    // 模拟平台原生命中（任意线程）：直调 Runtime 交来的派发闭包。
    void fire(std::string_view id) {
        const auto it = callbacks.find(std::string(id));
        if (it != callbacks.end() && it->second) {
            it->second();
        }
    }

    static std::vector<std::string> log;
    std::map<std::string, std::function<void()>> callbacks;
    bool supported = true;
    Status next_status = Status::Ok;
};

std::vector<std::string> RecordingPlatform::log;

bool log_contains_tail(const std::vector<std::string>& expected) {
    if (RecordingPlatform::log.size() < expected.size()) {
        return false;
    }
    const std::size_t begin = RecordingPlatform::log.size() - expected.size();
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (RecordingPlatform::log[begin + i] != expected[i]) {
            return false;
        }
    }
    return true;
}

// 带真实 UI 循环线程的假平台（同 main_thread_dispatch_test 形态）：
// post 入队、loop 线程排空，用于证明 A② 收口。
class LoopPlatform final : public Platform {
   public:
    PlatformInfo info() const override { return {"loopfake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        return std::unexpected(Status::NotSupported);
    }
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::unexpected(Status::NotSupported);
    }

    int run() override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ui_thread_ = std::this_thread::get_id();
            loop_ready_ = true;
        }
        cv_.notify_all();
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
                if (queue_.empty()) {
                    return 0;
                }
                task = std::move(queue_.front());
                queue_.pop_front();
            }
            task();
        }
    }
    void quit() override {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        cv_.notify_all();
    }
    void post(std::function<void()> task) override {
        if (!task) {
            return;
        }
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            queue_.push_back(std::move(task));
        }
        cv_.notify_one();
    }
    bool running_on_ui_thread() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return !loop_ready_ || std::this_thread::get_id() == ui_thread_;
    }

    bool hotkey_supported() const override { return true; }
    Status register_hotkey(std::string_view id, std::string_view,
                           std::function<void()> on_hit) override {
        callbacks[std::string(id)] = std::move(on_hit);
        return Status::Ok;
    }
    bool unregister_hotkey(std::string_view id) override {
        return callbacks.erase(std::string(id)) > 0;
    }
    void fire(std::string_view id) {
        const auto it = callbacks.find(std::string(id));
        if (it != callbacks.end() && it->second) {
            it->second();
        }
    }

    void wait_loop_ready() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return loop_ready_; });
    }
    std::thread::id ui_thread() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return ui_thread_;
    }

   private:
    std::map<std::string, std::function<void()>> callbacks;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    std::thread::id ui_thread_;
    bool loop_ready_ = false;
    bool stopping_ = false;
};

void test_null_platform_zero_break() {
    auto platform = fns::kernel::make_null_platform();
    CHECK(!platform->hotkey_supported());
    CHECK(platform->register_hotkey("a", "Ctrl+M", {}) == Status::NotSupported);
    CHECK(!platform->unregister_hotkey("a"));

    Runtime app(make_config(), fns::kernel::make_null_platform());
    (void)app.initialize();  // 无头后端建不出窗口，但命令注册已完成。
    CHECK(!app.hotkey_supported());
    CHECK(app.register_hotkey("a", "Ctrl+Alt+M") == Status::NotSupported);
    const auto result =
        app.commands().invoke("hotkey.register", R"({"id":"a","combo":"Ctrl+Alt+M"})");
    CHECK(!result.has_value());
    if (!result.has_value()) {
        CHECK(result.error().code == Status::NotSupported);
        // 三要素 detail：发生了什么 + 具体值 + 改哪里。
        CHECK(result.error().detail.find("不支持全局快捷键") != std::string::npos);
        CHECK(result.error().detail.find("Wayland") != std::string::npos);
    }
    CHECK(app.unregister_hotkey("a") == false);
    const auto empty_list = app.commands().invoke("hotkey.list", "{}");
    CHECK(empty_list.has_value() && *empty_list == "[]");
}

void test_registration_contract() {
    RecordingPlatform::log.clear();
    auto fake = std::make_unique<RecordingPlatform>();
    RecordingPlatform* hk = fake.get();
    Runtime app(make_config(), std::move(fake));
    (void)app.initialize();

    int hits = 0;
    std::vector<std::string> events;
    const auto subscription = app.events().subscribe(
        "hotkey.pressed", [&](std::string_view payload) { events.emplace_back(payload); });
    CHECK(app.hotkey_supported());

    // 注册：combo 归一后进后端。
    CHECK(app.register_hotkey("a", "ctrl+ALT+m", [&hits] { ++hits; }) == Status::Ok);
    CHECK(log_contains_tail({"reg:a:Ctrl+Alt+M"}));
    CHECK(app.hotkeys().size() == 1);
    CHECK(app.hotkeys()[0] == std::make_pair(std::string("a"), std::string("Ctrl+Alt+M")));

    // 重复 id＝替换：先卸后装，顺序严格。
    CHECK(app.register_hotkey("a", "Ctrl+Shift+Q", [&hits] { ++hits; }) == Status::Ok);
    CHECK(log_contains_tail({"unreg:a", "reg:a:Ctrl+Shift+Q"}));
    CHECK(app.hotkeys().size() == 1);

    // 本进程内同 combo 被其他 id 占用：Conflict，且不触平台、不改表。
    CHECK(app.register_hotkey("b", "ctrl+shift+q", nullptr) == Status::Conflict);
    CHECK(app.hotkeys().size() == 1);

    // 后端报占用（跨进程）：Conflict 透传，表不入账。
    hk->next_status = Status::Conflict;
    CHECK(app.register_hotkey("c", "Ctrl+C", nullptr) == Status::Conflict);
    CHECK(app.hotkeys().size() == 1);
    // 后端报权限（macOS Forbidden）：透传。
    hk->next_status = Status::Forbidden;
    CHECK(app.register_hotkey("d", "Ctrl+D", nullptr) == Status::Forbidden);
    CHECK(app.hotkeys().size() == 1);

    // 参数校验：非法 combo / 空 id 不下平台。
    const std::size_t log_before = RecordingPlatform::log.size();
    CHECK(app.register_hotkey("e", "M") == Status::InvalidArgument);
    CHECK(app.register_hotkey("e", "Ctrl+Meta+M") == Status::InvalidArgument);
    CHECK(app.register_hotkey("", "Ctrl+M") == Status::InvalidArgument);
    CHECK(RecordingPlatform::log.size() == log_before);

    // 命中派发：回调 + hotkey.pressed 各恰一次，payload 含 id 与规范 combo。
    CHECK(app.register_hotkey("f", "Win+Shift+S", [&hits] { ++hits; }) == Status::Ok);
    hk->fire("f");
    CHECK(hits == 1);
    CHECK(events.size() == 1);
    if (!events.empty()) {
        CHECK(events[0] == R"({"id":"f","combo":"Shift+Super+S"})");
    }
    // 注销后命中不再触发任何回调/事件。
    CHECK(app.unregister_hotkey("f"));
    hk->fire("f");
    CHECK(hits == 1);
    CHECK(events.size() == 1);
    // 幂等：重复注销回 false 且不再触平台。
    CHECK(!app.unregister_hotkey("f"));
    CHECK(!app.unregister_hotkey("never-existed"));
    CHECK(log_contains_tail({"unreg:f"}));
    CHECK(app.events().unsubscribe(subscription));
}

void test_commands_surface() {
    RecordingPlatform::log.clear();
    auto fake = std::make_unique<RecordingPlatform>();
    RecordingPlatform* hk = fake.get();
    Runtime app(make_config(), std::move(fake));
    (void)app.initialize();

    const auto* descriptor = app.commands().find("hotkey.register");
    CHECK(descriptor != nullptr);
    if (descriptor != nullptr) {
        CHECK(descriptor->exec_on == ExecOn::Main);
        CHECK(descriptor->capability == "hotkey.register");
    }
    CHECK(app.commands().find("hotkey.unregister") != nullptr);
    CHECK(app.commands().find("hotkey.list") != nullptr);

    std::vector<std::string> events;
    app.events().subscribe("hotkey.pressed",
                           [&](std::string_view payload) { events.emplace_back(payload); });

    const auto ok = app.commands().invoke("hotkey.register", R"({"id":"show","combo":"Alt+F4"})");
    CHECK(ok.has_value() && *ok == "true");
    CHECK(log_contains_tail({"reg:show:Alt+F4"}));

    // 命令路径注册的回调为空也会发事件（应用侧只订事件）。
    hk->fire("show");
    CHECK(events.size() == 1 && events[0] == R"({"id":"show","combo":"Alt+F4"})");

    const auto bad_payload = app.commands().invoke("hotkey.register", R"({"id":"x"})");
    CHECK(!bad_payload.has_value());
    if (!bad_payload.has_value()) {
        CHECK(bad_payload.error().code == Status::InvalidArgument);
        CHECK(bad_payload.error().detail.find("combo") != std::string::npos);
    }
    const auto bad_combo = app.commands().invoke("hotkey.register", R"({"id":"x","combo":"F9"})");
    CHECK(!bad_combo.has_value());
    if (!bad_combo.has_value()) {
        CHECK(bad_combo.error().code == Status::InvalidArgument);
        CHECK(bad_combo.error().detail.find("至少一个修饰键") != std::string::npos);
    }

    const auto listed = app.commands().invoke("hotkey.list", "{}");
    CHECK(listed.has_value() && *listed == R"([{"id":"show","combo":"Alt+F4"}])");

    const auto removed = app.commands().invoke("hotkey.unregister", R"({"id":"show"})");
    CHECK(removed.has_value() && *removed == "true");
    const auto again = app.commands().invoke("hotkey.unregister", R"({"id":"show"})");
    CHECK(again.has_value() && *again == "false");  // 幂等：不报错，回 false。

    // 特殊字符 id 的 payload 转义完整性。
    CHECK(app.register_hotkey("k\"x", "Ctrl+J", nullptr) == Status::Ok);
    const auto escaped = app.commands().invoke("hotkey.list", "{}");
    CHECK(escaped.has_value() && escaped->find("k\\\"x") != std::string::npos);
    hk->fire("k\"x");
    CHECK(events.size() == 2);
    if (events.size() == 2) {
        // MSVC：CHECK(#cond) 实参含带 \" 的 raw string 会破字面量（C2017），期望串提出为变量。
        const std::string expected_escaped = R"({"id":"k\"x","combo":"Ctrl+J"})";
        CHECK(events[1] == expected_escaped);
    }
}

void test_wrong_thread_rejected() {
    // 与真实后端同构的 off-UI 判定：装配前 running_on_ui_thread 已为 false。
    class MinimalFake final : public Platform {
       public:
        PlatformInfo info() const override { return {"fake", "none", true}; }
        Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
            return std::unexpected(Status::NotSupported);
        }
        Result<std::unique_ptr<WebView>> create_webview(Window&) override {
            return std::unexpected(Status::NotSupported);
        }
        int run() override { return 0; }
        void quit() override {}
        void post(std::function<void()> task) override {
            if (task) {
                task();
            }
        }
        bool hotkey_supported() const override { return true; }
        bool running_on_ui_thread() const override { return false; }
        Status register_hotkey(std::string_view, std::string_view, std::function<void()>) override {
            ++backend_reg_calls;
            return Status::Ok;
        }
        int backend_reg_calls = 0;
    };
    auto fake = std::make_unique<MinimalFake>();
    MinimalFake* hk = fake.get();
    Runtime app(make_config(), std::move(fake));
    (void)app.initialize();
    CHECK(app.register_hotkey("a", "Ctrl+Alt+M") == Status::WrongThread);
    CHECK(hk->backend_reg_calls == 0);
}

// A② 收口（变异必红锚点）：worker 线程命中必须经 post 切回 UI 线程。
void test_hit_marshals_to_ui_thread() {
    auto loop = std::make_unique<LoopPlatform>();
    LoopPlatform* hk = loop.get();
    Runtime app(make_config(), std::move(loop));
    // 装配期（run 未起）注册：按 UI 线程直调语义放行。
    (void)app.initialize();
    CHECK(app.register_hotkey("a", "Ctrl+Alt+M", nullptr) == Status::Ok);

    std::atomic<int> hits{0};
    std::atomic<bool> done{false};
    std::atomic<bool> event_done{false};
    std::thread::id callback_thread;
    std::thread::id event_thread;
    app.events().subscribe("hotkey.pressed", [&](std::string_view) {
        event_thread = std::this_thread::get_id();
        event_done.store(true);
    });
    // "b" 同样在装配期注册（run 起后主线程已非 UI 线程）。
    CHECK(app.register_hotkey("b", "Ctrl+B", [&] {
        callback_thread = std::this_thread::get_id();
        hits.fetch_add(1);
        done.store(true);
    }) == Status::Ok);

    std::thread ui_loop([hk] { hk->run(); });
    hk->wait_loop_ready();
    const std::thread::id ui_thread = hk->ui_thread();

    // 从第三方线程模拟原生触发（Win WM_HOTKEY 线程等价场景）。
    std::thread native_side([&] { hk->fire("b"); });
    native_side.join();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while ((!done.load() || !event_done.load()) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(done.load());
    CHECK(event_done.load());  // 事件订阅者未跑完就读线程 id＝本用例自身竞态
    CHECK(hits.load() == 1);
    CHECK(callback_thread == ui_thread);  // 摘掉派发闭包的 post → 此行必红。
    CHECK(event_thread == ui_thread);     // hotkey.pressed 同线程收口。

    hk->quit();
    ui_loop.join();
}

void test_destructor_unregisters_all() {
    RecordingPlatform::log.clear();
    {
        auto fake = std::make_unique<RecordingPlatform>();
        Runtime app(make_config(), std::move(fake));
        (void)app.initialize();
        CHECK(app.register_hotkey("a", "Ctrl+Alt+M", nullptr) == Status::Ok);
        CHECK(app.register_hotkey("b", "Ctrl+B", nullptr) == Status::Ok);
    }
    CHECK(log_contains_tail({"unreg:a", "unreg:b"}));
}

}  // namespace

int main() {
    test_null_platform_zero_break();
    test_registration_contract();
    test_commands_surface();
    test_wrong_thread_rejected();
    test_hit_marshals_to_ui_thread();
    test_destructor_unregisters_all();

    std::printf("hotkey_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
