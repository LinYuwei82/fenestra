// 系统界面集成：菜单模型、托盘封装与通知校验（全部无副作用）。
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/menu.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/tray.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::Menu;
using fns::kernel::MenuBuilder;
using fns::kernel::MenuItem;
using fns::kernel::MenuItemKind;
using fns::kernel::Notification;
using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::Status;
using fns::kernel::TrayIcon;
using fns::kernel::TrayOptions;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;

// 记录调用的假平台：验证 TrayIcon 与 Runtime 的转发逻辑。
class FakePlatform final : public Platform {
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

    bool tray_supported() const override { return true; }
    bool tray_show(const TrayOptions& options) override {
        shown = true;
        tooltip = options.tooltip;
        return true;
    }
    void tray_hide() override { shown = false; }
    bool tray_set_tooltip(std::string_view text) override {
        tooltip = std::string(text);
        return true;
    }
    bool tray_set_menu(const Menu& value) override {
        menu = value;
        return true;
    }
    void tray_set_handlers(std::function<void()> activate_handler,
                           std::function<void(std::string_view)> command_handler) override {
        activate = std::move(activate_handler);
        command = std::move(command_handler);
    }
    bool notify(const Notification&) override {
        ++notified;
        return true;
    }
    bool clipboard_set_text(std::string_view text) override {
        clipboard = std::string(text);
        return true;
    }
    std::optional<std::string> clipboard_get_text() const override {
        if (clipboard.empty()) {
            return std::nullopt;
        }
        return clipboard;
    }
    bool set_menu_bar(Window&, const Menu& value,
                      std::function<void(std::string_view)> handler) override {
        menu_bar_installed = true;
        menu_bar = value;
        menu_bar_command = std::move(handler);
        return true;
    }

    bool shown = false;
    std::string tooltip;
    Menu menu;
    std::function<void()> activate;
    std::function<void(std::string_view)> command;
    int notified = 0;
    std::string clipboard;
    bool menu_bar_installed = false;
    Menu menu_bar;
    std::function<void(std::string_view)> menu_bar_command;
};

Menu sample_menu() {
    return MenuBuilder()
        .command("open", "Open")
        .separator()
        .submenu("Advanced", MenuBuilder().command("settings", "Settings", false, true).build())
        .build();
}

void check_menu_model() {
    const Menu menu = sample_menu();
    CHECK(validate_menu(menu).empty());
    CHECK(fns::kernel::count_menu_commands(menu) == 2);

    const MenuItem* open = fns::kernel::find_menu_item(menu, "open");
    CHECK(open != nullptr && open->label == "Open");
    const MenuItem* settings = fns::kernel::find_menu_item(menu, "settings");
    CHECK(settings != nullptr && !settings->enabled && settings->checked);
    CHECK(fns::kernel::find_menu_item(menu, "missing") == nullptr);

    // 重复 id、空子菜单与携带 id 的分隔符都必须被拒绝。
    Menu duplicate;
    duplicate.push_back({MenuItemKind::Command, "dup", "A", "", true, false, {}, ""});
    duplicate.push_back({MenuItemKind::Command, "dup", "B", "", true, false, {}, ""});
    CHECK(!validate_menu(duplicate).empty());

    Menu empty_submenu;
    empty_submenu.push_back({MenuItemKind::Submenu, "", "Empty", "", true, false, {}, ""});
    CHECK(!validate_menu(empty_submenu).empty());

    Menu bad_separator;
    bad_separator.push_back({MenuItemKind::Separator, "sep", "", "", true, false, {}, ""});
    CHECK(!validate_menu(bad_separator).empty());

    Menu empty_id;
    empty_id.push_back({MenuItemKind::Command, "", "NoId", "", true, false, {}, ""});
    CHECK(!validate_menu(empty_id).empty());
}

void check_tray(FakePlatform& platform) {
    int activated = 0;
    std::string command_id;

    {
        TrayIcon tray(platform);
        CHECK(tray.supported());
        CHECK(!tray.visible());

        tray.on_activate([&activated] { ++activated; });
        tray.on_command([&command_id](std::string_view id) { command_id = std::string(id); });

        TrayOptions options;
        options.tooltip = "Fenestra Test";
        CHECK(tray.show(options));
        CHECK(tray.visible());
        CHECK(platform.shown);
        CHECK(platform.tooltip == "Fenestra Test");

        CHECK(!tray.set_menu(Menu{{MenuItemKind::Command, "", "bad", "", true, false, {}, ""}}));
        CHECK(tray.set_menu(sample_menu()));
        CHECK(platform.menu.size() == 3);

        CHECK(tray.set_tooltip("New Tooltip"));
        CHECK(platform.tooltip == "New Tooltip");

        // 平台触发的回调应转发到注册的处理器。
        CHECK(platform.activate != nullptr);
        platform.activate();
        CHECK(activated == 1);
        platform.command("settings");
        CHECK(command_id == "settings");

        tray.hide();
        CHECK(!tray.visible());
        CHECK(!platform.shown);
    }

    // 析构后平台不再持有回调。
    CHECK(platform.activate == nullptr);
    CHECK(platform.command == nullptr);
}

void check_null_platform() {
    auto null_platform = fns::kernel::make_null_platform();
    TrayIcon tray(*null_platform);
    CHECK(!tray.supported());
    CHECK(!tray.show());
    CHECK(!tray.visible());
    CHECK(!null_platform->notify(Notification{"title", "body", false, ""}));
    CHECK(!null_platform->clipboard_set_text("text"));
    CHECK(!null_platform->clipboard_get_text().has_value());
}

void check_notification() {
    CHECK(fns::kernel::valid_notification(Notification{"Title", "", false, ""}));
    CHECK(fns::kernel::valid_notification(Notification{"Title", "Body", true, ""}));
    CHECK(!fns::kernel::valid_notification(Notification{"", "Body", false, ""}));
    CHECK(!fns::kernel::valid_notification(Notification{"Ti\ntle", "Body", false, ""}));
    CHECK(!fns::kernel::valid_notification(
        Notification{"Title", std::string("Bo\0dy", 5), false, ""}));
}

void check_runtime() {
    fns::kernel::RuntimeConfig config;
    config.start_url = "about:blank";
    fns::kernel::Runtime runtime(std::move(config),
                                 std::make_unique<FakePlatform>());
    (void)runtime.initialize();

    CHECK(runtime.tray().supported());
    CHECK(runtime.notify(Notification{"Title", "Body", false, ""}));
    CHECK(!runtime.notify(Notification{"", "Body", false, ""}));

    // 剪贴板与打印转发到平台/WebView；假平台没有窗口，打印应失败。
    CHECK(runtime.set_clipboard_text("hello"));
    CHECK(runtime.clipboard_text() == std::optional<std::string>("hello"));
    CHECK(!runtime.print_page());

    // 非法菜单被拒绝，合法菜单安装到已有窗口并与事件总线对接。
    Menu duplicate;
    duplicate.push_back({MenuItemKind::Command, "x", "X", "", true, false, {}, ""});
    duplicate.push_back({MenuItemKind::Command, "x", "Y", "", true, false, {}, ""});
    CHECK(!runtime.set_menu_bar(duplicate));
    CHECK(runtime.menu_bar().empty());

    std::string published;
    (void)runtime.events().subscribe("menu.command",
                                     [&published](std::string_view payload) {
                                         published = std::string(payload);
                                     });
    CHECK(runtime.set_menu_bar(sample_menu()));
    CHECK(runtime.menu_bar().size() == 3);
}

}  // namespace

int main() {
    check_menu_model();
    check_notification();
    check_null_platform();

    FakePlatform platform;
    check_tray(platform);

    check_runtime();

    if (g_failures != 0) {
        std::fprintf(stderr, "system_ui_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("system_ui_test: ALL PASS\n");
    return 0;
}
