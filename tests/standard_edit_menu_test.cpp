// 标准编辑菜单：菜单模型、校验与 Runtime 走 WebView 编辑通道（不发 menu.command）。
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "capability_test_util.h"
#include "fns/kernel/menu.h"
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

using fns::kernel::StandardEditCommand;

void check_menu_model() {
    const fns::kernel::Menu menu =
        fns::kernel::MenuBuilder{}
            .standard(StandardEditCommand::Cut, "Cut", "Ctrl+X")
            .standard(StandardEditCommand::Copy, "Copy", "Ctrl+C")
            .separator()
            .standard(StandardEditCommand::SelectAll, "Select All", "Ctrl+A")
            .build();
    CHECK(menu.size() == 4);
    CHECK(menu[0].standard == StandardEditCommand::Cut);
    CHECK(menu[0].id == "standard.cut");
    CHECK(menu[0].accelerator == "Ctrl+X");
    CHECK(menu[2].kind == fns::kernel::MenuItemKind::Separator);
    CHECK(fns::kernel::validate_menu(menu).empty());

    fns::kernel::Menu invalid;
    fns::kernel::MenuItem separator;
    separator.kind = fns::kernel::MenuItemKind::Separator;
    separator.standard = StandardEditCommand::Paste;
    invalid.push_back(separator);
    CHECK(!fns::kernel::validate_menu(invalid).empty());
}

void check_null_platform() {
    const auto platform = fns::kernel::make_null_platform();
    auto window = platform->create_window({});
    CHECK(window.has_value());
    auto webview = platform->create_webview(**window);
    CHECK(webview.has_value());
    CHECK((*webview)->perform_standard_edit(StandardEditCommand::Cut) ==
          fns::kernel::Status::NotSupported);
}

void check_runtime_routing() {
    auto platform = std::make_unique<fns_test::RecordingPlatform>();
    auto* raw = platform.get();
    fns::kernel::RuntimeConfig config;
    config.start_url = "about:blank";
    config.crash_handler_enabled = false;
    fns::kernel::Runtime runtime(std::move(config), std::move(platform));
    CHECK(runtime.initialize());

    fns::kernel::Menu menu = fns::kernel::MenuBuilder{}
                                 .standard(StandardEditCommand::Copy, "Copy")
                                 .command("app.custom", "Custom")
                                 .build();
    CHECK(runtime.set_menu_bar(std::move(menu)));
    CHECK(raw->menu_callback != nullptr);

    std::vector<std::string> events;
    runtime.events().subscribe("menu.command",
                               [&events](std::string_view id) { events.emplace_back(id); });

    raw->menu_callback("standard.copy");
    CHECK(raw->webview != nullptr);
    CHECK(raw->webview->standard_edits.size() == 1);
    CHECK(!raw->webview->standard_edits.empty() &&
          raw->webview->standard_edits.back() == StandardEditCommand::Copy);
    CHECK(events.empty());

    // 普通命令仍走事件总线，行为保持不变。
    raw->menu_callback("app.custom");
    CHECK(events.size() == 1);
    CHECK(!events.empty() && events[0] == "app.custom");
    CHECK(raw->webview->standard_edits.size() == 1);

    CHECK(runtime.perform_standard_edit(StandardEditCommand::Paste, 9) ==
          fns::kernel::Status::InvalidArgument);
}

}  // namespace

int main() {
    check_menu_model();
    check_null_platform();
    check_runtime_routing();

    if (g_failures != 0) {
        std::fprintf(stderr, "standard_edit_menu_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("standard_edit_menu_test: ALL PASS\n");
    return 0;
}
