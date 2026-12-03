// macOS 退出拦截两个真机坑的回归测试：
//   1. 空菜单时也必须装主菜单，且应用菜单里的「退出」带 Cmd+Q key equivalent；
//   2. 拦截状态是进程级的——文件打开事件替换 NSApp.delegate 后状态不丢。
#import <Cocoa/Cocoa.h>

#include <cstdio>
#include <string_view>

#include "cocoa_app_terminate.h"
#include "cocoa_quit_alert.h"
#include "cocoa_system.h"
#include "fns/kernel/menu.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// 坑 1：即使应用菜单为空，set_menu_bar 也应装出主菜单，退出项必须有 Cmd+Q。
void check_empty_menu_still_has_quit_key_equivalent() {
    @autoreleasepool {
        // 不进入 run loop；仅创建 NSApplication 以便 setMainMenu 有接收者。
        [NSApplication sharedApplication];
        fns::kernel::cocoa_detail::SystemIntegration system;
        const fns::kernel::Menu empty;
        CHECK(system.set_menu_bar(nullptr, empty, [](std::string_view) {}));

        NSMenu* main = NSApp.mainMenu;
        CHECK(main != nil);
        CHECK(main.numberOfItems >= 1);
        NSMenuItem* app_item = main.itemArray.firstObject;
        CHECK(app_item.submenu != nil);
        NSMenuItem* quit = app_item.submenu.itemArray.firstObject;
        CHECK(quit != nil);
        CHECK([quit.keyEquivalent isEqualToString:@"q"]);
        CHECK(quit.action == @selector(terminate:));

        // 应用随后设置真实菜单（空菜单 → 非空菜单）：复用的应用菜单必须先与
        // 旧主菜单解绑，否则 NSMenuItem.setSubmenu: 断言会抛异常终止进程。
        const fns::kernel::Menu app_menu = fns::kernel::MenuBuilder{}
                                               .command("app.custom", "Custom")
                                               .build();
        CHECK(system.set_menu_bar(nullptr, app_menu, [](std::string_view) {}));
        NSMenu* rebuilt = NSApp.mainMenu;
        CHECK(rebuilt != nil && rebuilt.numberOfItems >= 2);
        NSMenuItem* rebuilt_app = rebuilt.itemArray.firstObject;
        CHECK(rebuilt_app.submenu != nil);
        NSMenuItem* rebuilt_quit = rebuilt_app.submenu.itemArray.firstObject;
        CHECK(rebuilt_quit != nil);
        CHECK([rebuilt_quit.keyEquivalent isEqualToString:@"q"]);
        CHECK(rebuilt_quit.action == @selector(terminate:));
    }
}

// 坑 1b：主菜单重建时应用插入的应用菜单项（关于/检查更新）必须保留。
// 第二次 set_menu_bar 会复用旧应用菜单；修复前未先解绑，AppKit 的
// -[NSMenuItem setSubmenu:] 会断言并终止进程。
void check_app_items_survive_menu_rebuild() {
    @autoreleasepool {
        [NSApplication sharedApplication];
        fns::kernel::cocoa_detail::SystemIntegration system;
        const fns::kernel::Menu menu = fns::kernel::MenuBuilder{}
                                           .command("app.custom", "Custom")
                                           .build();
        CHECK(system.set_menu_bar(nullptr, menu, [](std::string_view) {}));

        NSMenu* app_menu = NSApp.mainMenu.itemArray.firstObject.submenu;
        CHECK(app_menu != nil);
        NSMenuItem* about = [[NSMenuItem alloc] initWithTitle:@"关于 Mote"
                                                       action:nil
                                                keyEquivalent:@""];
        NSMenuItem* check = [[NSMenuItem alloc] initWithTitle:@"检查更新…"
                                                       action:nil
                                                keyEquivalent:@""];
        [app_menu insertItem:about atIndex:0];
        [app_menu insertItem:check atIndex:1];
        CHECK([app_menu itemWithTitle:@"关于 Mote"] != nil);
        CHECK([app_menu itemWithTitle:@"检查更新…"] != nil);

        // 第二次 set_menu_bar：触发主菜单重建与旧应用菜单复用。
        BOOL rebuilt = NO;
        @try {
            rebuilt = system.set_menu_bar(nullptr, menu, [](std::string_view) {});
        } @catch (NSException* exception) {
            std::fprintf(stderr, "FAIL %s:%d: set_menu_bar threw %s: %s\n", __FILE__,
                         __LINE__, exception.name.UTF8String, exception.reason.UTF8String);
            ++g_failures;
        }
        CHECK(rebuilt);

        NSMenuItem* rebuilt_app = NSApp.mainMenu.itemArray.firstObject;
        CHECK(rebuilt_app != nil);
        CHECK(rebuilt_app.submenu != nil);
        CHECK([rebuilt_app.submenu itemWithTitle:@"关于 Mote"] != nil);
        CHECK([rebuilt_app.submenu itemWithTitle:@"检查更新…"] != nil);
    }
}

// 坑 2：状态放在进程级；delegate 被替换（此处表现为换一个调用点）后仍然拦截。
void check_quit_state_is_process_level() {
    __block int calls = 0;
    fns::kernel::cocoa_detail::set_quit_request_handler(true, ^BOOL {
      ++calls;
      return NO;
    });

    // 第一个 delegate 询问：悬置并回调。
    CHECK(fns::kernel::cocoa_detail::should_terminate_app() == NO);
    CHECK(calls == 1);

    // 文件打开事件替换 delegate 后，另一个 delegate 再问：仍走同一份状态。
    CHECK(fns::kernel::cocoa_detail::should_terminate_app() == NO);
    CHECK(calls == 2);

    // 放行只消费一次，之后恢复拦截。
    fns::kernel::cocoa_detail::allow_next_terminate();
    CHECK(fns::kernel::cocoa_detail::should_terminate_app() == YES);
    CHECK(calls == 2);
    CHECK(fns::kernel::cocoa_detail::should_terminate_app() == NO);
    CHECK(calls == 3);

    // 解除拦截后恢复系统默认退出。
    fns::kernel::cocoa_detail::set_quit_request_handler(false, nil);
    CHECK(fns::kernel::cocoa_detail::should_terminate_app() == YES);
    CHECK(calls == 3);
}

// 三选一退出框：按钮顺序必须固定为 保存 / 不保存 / 取消，runModal 返回值
// 与顺序一一对应（First/Second/Third）；二选一模式不应出现保存按钮。
void check_quit_alert_button_shape() {
    @autoreleasepool {
        fns::kernel::ConfirmDialogOptions options;
        options.title = "退出测试？";
        options.message = "有未保存的修改。";
        options.save_label = "保存";
        options.confirm_label = "不保存";
        options.cancel_label = "取消";

        NSAlert* three = fns::kernel::cocoa_detail::make_quit_alert(options, true);
        CHECK(three != nil);
        CHECK(three.buttons.count == 3);
        CHECK([[three.buttons[0] title] isEqualToString:@"保存"]);
        CHECK([[three.buttons[1] title] isEqualToString:@"不保存"]);
        CHECK([[three.buttons[2] title] isEqualToString:@"取消"]);
        CHECK([three.messageText isEqualToString:@"退出测试？"]);
        CHECK([three.informativeText isEqualToString:@"有未保存的修改。"]);

        NSAlert* two = fns::kernel::cocoa_detail::make_quit_alert(options, false);
        CHECK(two != nil);
        CHECK(two.buttons.count == 2);
        CHECK([[two.buttons[0] title] isEqualToString:@"不保存"]);
        CHECK([[two.buttons[1] title] isEqualToString:@"取消"]);
    }
}

}  // namespace

int main() {
    check_empty_menu_still_has_quit_key_equivalent();
    check_app_items_survive_menu_rebuild();
    check_quit_state_is_process_level();
    check_quit_alert_button_shape();

    if (g_failures != 0) {
        std::fprintf(stderr, "cocoa_quit_guard_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("cocoa_quit_guard_test: ALL PASS\n");
    return 0;
}
