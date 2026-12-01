// 无障碍：可访问名称/角色、系统偏好注入、焦点管理与原生控件名称。
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/accessibility.h"
#include "fns/kernel/menu.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"
#include "fns/kernel/system.h"
#include "fns/kernel/webview.h"
#include "fns/kernel/window.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::AccessibilityOptions;
using fns::kernel::AccessibilityPreferences;
using fns::kernel::AccessibilitySupport;
using fns::kernel::AccessibleRole;
using fns::kernel::Extent;
using fns::kernel::Menu;
using fns::kernel::MenuItem;
using fns::kernel::MenuItemKind;
using fns::kernel::MessageCallback;
using fns::kernel::NavigationCallback;
using fns::kernel::Notification;
using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::Status;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;

bool contains(std::string_view text, std::string_view needle) {
    return text.find(needle) != std::string_view::npos;
}

// 记录无障碍调用，供 Runtime 转发断言使用。
struct Recorded {
    std::string window_name;
    AccessibleRole role = AccessibleRole::Window;
    std::string webview_name;
    bool tab_cycle = false;
    bool focused = false;
    std::vector<std::string> scripts;
    AccessibilityPreferences preferences{true, false, true, true};
};

class FakeWindow final : public Window {
   public:
    explicit FakeWindow(std::shared_ptr<Recorded> recorded) : recorded_(std::move(recorded)) {}

    void show() override { open_ = true; }
    void hide() override {}
    void close() override { open_ = false; }
    bool is_open() const override { return open_; }
    void set_title(std::string_view title) override { title_ = std::string(title); }
    Extent client_size() const override { return {800, 600}; }

    Status set_accessible_name(std::string_view name) override {
        if (name.empty()) {
            return Status::InvalidArgument;
        }
        recorded_->window_name = std::string(name);
        return Status::Ok;
    }
    Status set_accessible_role(AccessibleRole role) override {
        recorded_->role = role;
        return Status::Ok;
    }

   private:
    std::shared_ptr<Recorded> recorded_;
    std::string title_;
    bool open_ = false;
};

class FakeWebView final : public WebView {
   public:
    explicit FakeWebView(std::shared_ptr<Recorded> recorded) : recorded_(std::move(recorded)) {}

    bool load_url(std::string_view) override {
        notify();
        return true;
    }
    bool load_html(std::string_view) override {
        notify();
        return true;
    }
    void eval(std::string_view script) override { recorded_->scripts.emplace_back(script); }
    void resize(int, int) override {}
    void on_navigation_completed(NavigationCallback callback) override {
        nav_cb_ = std::move(callback);
    }
    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }
    void post_text(std::string_view) override {}
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    Status set_accessible_name(std::string_view name) override {
        if (name.empty()) {
            return Status::InvalidArgument;
        }
        recorded_->webview_name = std::string(name);
        return Status::Ok;
    }
    Status focus_webview() override {
        recorded_->focused = true;
        return Status::Ok;
    }
    Status set_tab_cycle(bool cycle) override {
        recorded_->tab_cycle = cycle;
        return Status::Ok;
    }

   private:
    void notify() {
        if (nav_cb_) {
            nav_cb_(true);
        }
    }

    std::shared_ptr<Recorded> recorded_;
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
};

class FakePlatform final : public Platform {
   public:
    FakePlatform() : recorded_(std::make_shared<Recorded>()) {}

    std::shared_ptr<Recorded> recorded() const { return recorded_; }

    PlatformInfo info() const override { return {"fake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        return std::make_unique<FakeWindow>(recorded_);
    }
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::make_unique<FakeWebView>(recorded_);
    }
    int run() override { return 0; }
    void quit() override {}
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }

    AccessibilitySupport accessibility_support() const override {
        AccessibilitySupport support;
        support.screen_reader = true;
        support.focus_management = true;
        // 关闭系统偏好轮询，避免测试中出现后台线程；偏好读取仍通过显式调用验证。
        support.system_preferences = false;
        support.menu_accessible_names = true;
        support.tray_accessible_names = true;
        support.notification_accessible_names = true;
        return support;
    }
    AccessibilityPreferences accessibility_preferences() const override {
        return recorded_->preferences;
    }

   private:
    std::shared_ptr<Recorded> recorded_;
};

void check_helpers() {
    CHECK(fns::kernel::accessible_role_name(AccessibleRole::Window) == "window");
    CHECK(fns::kernel::accessible_role_name(AccessibleRole::Dialog) == "dialog");
    CHECK(fns::kernel::accessible_role_name(AccessibleRole::Alert) == "alert");
    CHECK(fns::kernel::accessible_role_name(AccessibleRole::Application) == "application");

    const AccessibilityPreferences preferences{true, true, false, true};
    const std::string json = fns::kernel::accessibility_preferences_json(preferences);
    CHECK(json ==
          "{\"supported\":true,\"screenReader\":true,\"highContrast\":false,"
          "\"reduceMotion\":true}");

    const std::string name_script = fns::kernel::accessible_name_script("A\"B");
    CHECK(contains(name_script, "aria-label"));
    CHECK(contains(name_script, "A\\\"B"));

    const std::string cycle_on = fns::kernel::tab_cycle_script(true);
    CHECK(contains(cycle_on, "__fnsTabCycle"));
    CHECK(contains(cycle_on, "querySelectorAll"));
    CHECK(contains(cycle_on, "addEventListener"));
    const std::string cycle_off = fns::kernel::tab_cycle_script(false);
    CHECK(contains(cycle_off, "removeEventListener"));
    CHECK(!contains(cycle_off, "querySelectorAll"));

    const std::string bootstrap = fns::kernel::accessibility_bootstrap_script(
        preferences, "Main", AccessibleRole::Dialog);
    CHECK(contains(bootstrap, "__fnsAccessibility"));
    CHECK(contains(bootstrap, "\"name\":\"Main\""));
    CHECK(contains(bootstrap, "\"role\":\"dialog\""));
    CHECK(contains(bootstrap, "\"reduceMotion\":true"));
    CHECK(contains(bootstrap, "data-fns-high-contrast"));
}

void check_menu_and_notification_names() {
    Menu menu;
    MenuItem item;
    item.kind = MenuItemKind::Command;
    item.id = "open";
    item.label = "Open";
    item.accessible_name = "Open document";
    menu.push_back(item);
    CHECK(fns::kernel::validate_menu(menu).empty());

    menu.front().accessible_name = "bad\nname";
    CHECK(!fns::kernel::validate_menu(menu).empty());

    CHECK(fns::kernel::valid_notification(Notification{"Title", "Body", false, "Spoken title"}));
    CHECK(!fns::kernel::valid_notification(Notification{"Title", "Body", false, "bad\nname"}));
}

void check_null_platform() {
    auto platform = fns::kernel::make_null_platform();
    const AccessibilitySupport support = platform->accessibility_support();
    CHECK(!support.screen_reader);
    CHECK(!support.focus_management);
    CHECK(!support.system_preferences);
    CHECK(!platform->accessibility_preferences().supported);

    auto window = platform->create_window({});
    CHECK(window.has_value());
    CHECK((*window)->set_accessible_name("name") == Status::NotSupported);
    CHECK((*window)->set_accessible_role(AccessibleRole::Dialog) == Status::NotSupported);

    auto webview = platform->create_webview(**window);
    CHECK(webview.has_value());
    CHECK((*webview)->set_accessible_name("name") == Status::NotSupported);
    CHECK((*webview)->focus_webview() == Status::NotSupported);
    CHECK((*webview)->set_tab_cycle(true) == Status::NotSupported);
}

void check_runtime_forwarding() {
    fns::kernel::RuntimeConfig config;
    config.start_html = "<html></html>";
    config.accessibility.name = "Main";
    config.accessibility.webview_name = "Content";
    config.accessibility.role = AccessibleRole::Dialog;
    config.accessibility.tab_cycle = true;

    auto platform = std::make_unique<FakePlatform>();
    const std::shared_ptr<Recorded> recorded = platform->recorded();
    fns::kernel::Runtime runtime(std::move(config), std::move(platform));

    CHECK(runtime.initialize());
    CHECK(recorded->window_name == "Main");
    CHECK(recorded->role == AccessibleRole::Dialog);
    CHECK(recorded->webview_name == "Content");
    CHECK(recorded->tab_cycle);

    CHECK(runtime.accessibility_support().focus_management);
    CHECK(runtime.accessibility_preferences().high_contrast);
    CHECK(runtime.focus_webview());
    CHECK(recorded->focused);

    bool injected = false;
    for (const std::string& script : recorded->scripts) {
        if (contains(script, "__fnsAccessibility") && contains(script, "\"name\":\"Main\"")) {
            injected = true;
        }
    }
    CHECK(injected);

    // 索引越界：如实返回 InvalidArgument。
    CHECK(runtime.apply_accessibility(AccessibilityOptions{}, 5) == Status::InvalidArgument);

    std::string payload;
    (void)runtime.events().subscribe("accessibility.changed",
                                     [&payload](std::string_view value) {
                                         payload = std::string(value);
                                     });
    recorded->preferences.reduce_motion = false;
    runtime.refresh_accessibility();
    CHECK(contains(payload, "\"reduceMotion\":false"));
}

void check_system_watcher() {
    std::mutex mutex;
    std::condition_variable cv;
    bool fired = false;
    bool reduce_motion = false;
    std::atomic<int> samples{0};

    fns::kernel::SystemWatcher watcher(
        [&](const fns::kernel::SystemSnapshot& snapshot) {
            const std::lock_guard<std::mutex> lock(mutex);
            fired = true;
            reduce_motion = snapshot.accessibility.reduce_motion;
            cv.notify_all();
        },
        20, [&samples] {
            fns::kernel::SystemSnapshot snapshot;
            snapshot.accessibility.supported = true;
            snapshot.accessibility.reduce_motion = samples.fetch_add(1) >= 1;
            return snapshot;
        });

    {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(cv.wait_for(lock, std::chrono::seconds(5), [&] { return fired; }));
    }
    CHECK(reduce_motion);
    watcher.stop();
}

}  // namespace

int main() {
    check_helpers();
    check_menu_and_notification_names();
    check_null_platform();
    check_runtime_forwarding();
    check_system_watcher();

    if (g_failures != 0) {
        std::fprintf(stderr, "accessibility_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("accessibility_test: ALL PASS\n");
    return 0;
}
