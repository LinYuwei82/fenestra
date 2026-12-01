// 系统集成人工验收样例：托盘、菜单栏、通知、剪贴板与多窗口层级。
// 运行后保持窗口，托盘或菜单选择 Quit 退出。
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>

#include "fns/kernel/menu.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/tray.h"

int main() {
    using fns::kernel::make_win32_platform;
    using fns::kernel::MenuBuilder;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;
    using fns::kernel::TrayOptions;

    RuntimeConfig config;
    config.window.title = "Fenestra System Smoke";
    config.window.width = 900;
    config.window.height = 600;
    config.start_html =
        "<!doctype html><html><head><meta charset=\"utf-8\">"
        "<title>System Smoke</title></head><body>"
        "<h1>Fenestra 系统集成</h1>"
        "<p>托盘菜单或应用菜单选择 Quit 退出。</p></body></html>";

    Runtime runtime(config, make_win32_platform());
    if (!runtime.initialize()) {
        std::fprintf(stderr, "system_smoke: initialize failed\n");
        return 1;
    }

    // 应用菜单栏：命令经 EventBus 的 menu.command 主题回传。
    (void)runtime.events().subscribe("menu.command", [&runtime](std::string_view id) {
        if (id == "quit") {
            runtime.quit();
        } else if (id == "about") {
            (void)runtime.notify({"Fenestra", "System integration sample", false});
        }
    });
    (void)runtime.set_menu_bar(MenuBuilder()
                                   .submenu("File", MenuBuilder().command("quit", "Quit").build())
                                   .command("about", "About")
                                   .build());

    // 托盘：与菜单栏共享同一套命令模型。
    fns::kernel::TrayIcon& tray = runtime.tray();
    if (tray.supported()) {
        tray.on_command([&runtime](std::string_view id) {
            if (id == "quit") {
                runtime.quit();
            } else if (id == "about") {
                (void)runtime.notify({"Fenestra", "Tray command received", false});
            }
        });
        TrayOptions options;
        options.tooltip = "Fenestra System Smoke";
        (void)tray.show(options);
        (void)tray.set_menu(
            MenuBuilder().command("about", "About").separator().command("quit", "Quit").build());
    }

    (void)runtime.set_clipboard_text("Fenestra system smoke");
    (void)runtime.notify({"Fenestra", "System integration ready", false});

    return runtime.run();
}
