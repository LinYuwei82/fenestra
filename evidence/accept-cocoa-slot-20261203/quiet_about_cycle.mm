// 验收注入（2026-12-03）：在真实 MoteFenestra 上自动循环“打开关于窗→原生关闭”，
// 以及“连开两次探槽位复用”，最后走 [NSApp terminate:] 退出路径。
// 模式由 AUTO_ABOUT_MODE 选择：cycle | reuse；CYCLES/秒数可用环境变量覆盖。
#import <Cocoa/Cocoa.h>
#import <objc/runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

@interface NSApplication (FnsAcceptInject)
- (void)fns_accept_activateIgnoringOtherApps:(BOOL)flag;
@end

@implementation NSApplication (FnsAcceptInject)
- (void)fns_accept_activateIgnoringOtherApps:(BOOL)flag { (void)flag; }
@end

@interface NSAlert (FnsAcceptInject)
- (NSModalResponse)fns_accept_runModal;
@end

@implementation NSAlert (FnsAcceptInject)
- (NSModalResponse)fns_accept_runModal {
    const char* mode = std::getenv("AUTO_ALERT");
    if (mode && std::strcmp(mode, "confirm") == 0) {
        std::fprintf(stderr, "ALERT_AUTO_CONFIRM\n");
        return NSAlertFirstButtonReturn;
    }
    if (mode && std::strcmp(mode, "cancel") == 0) {
        std::fprintf(stderr, "ALERT_AUTO_CANCEL\n");
        return NSAlertSecondButtonReturn;
    }
    return [self fns_accept_runModal];
}
@end

static NSInteger AboutWindowCount() {
    NSInteger count = 0;
    for (NSWindow* window in NSApp.windows) {
        if ([window.title isEqualToString:@"关于 Mote"] ||
            ([window.title containsString:@"About"] && window.isVisible)) {
            ++count;
        }
    }
    return count;
}

static void TriggerAboutMenu() {
    NSMenuItem* about_item = nil;
    for (NSMenuItem* app_item in NSApp.mainMenu.itemArray) {
        for (NSMenuItem* item in app_item.submenu.itemArray) {
            if ([item.title isEqualToString:@"关于 Mote"]) about_item = item;
        }
    }
    if (about_item != nil) {
        [NSApp sendAction:about_item.action to:about_item.target from:about_item];
    } else {
        std::fprintf(stderr, "AUTO_MOTE_ABOUT_MENU_MISSING\n");
    }
}

static void CloseTopAboutWindow() {
    for (NSWindow* window in NSApp.windows) {
        if ([window.title isEqualToString:@"关于 Mote"]) {
            std::fprintf(stderr, "AUTO_MOTE_CLOSE_ABOUT window=%p\n", (__bridge void*)window);
            [window performClose:nil];
            return;
        }
    }
    std::fprintf(stderr, "AUTO_MOTE_CLOSE_ABOUT_MISSING\n");
}

static double EnvSeconds(const char* name, double fallback) {
    const char* v = std::getenv(name);
    return v != nullptr ? std::atof(v) : fallback;
}

static long EnvLong(const char* name, long fallback) {
    const char* v = std::getenv(name);
    return v != nullptr ? std::atol(v) : fallback;
}

static void After(double seconds, dispatch_block_t block) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(seconds * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), block);
}

static void ScheduleAboutAutomation() {
    const char* mode = std::getenv("AUTO_ABOUT_MODE");
    if (mode == nullptr) return;
    const double t0 = EnvSeconds("AUTO_ABOUT_T0", 2.5);
    const long cycles = EnvLong("AUTO_ABOUT_CYCLES", 3);

    if (std::strcmp(mode, "cycle") == 0) {
        // 每轮：打开关于窗 → 0.7s 后原生 performClose。末轮关闭后再等 1.2s 退出。
        for (long i = 0; i < cycles; ++i) {
            const double base = t0 + i * 1.6;
            After(base, ^{
              TriggerAboutMenu();
              std::fprintf(stderr, "CYCLE_OPEN %ld about_count=%ld\n", i,
                           (long)AboutWindowCount());
            });
            After(base + 0.7, ^{ CloseTopAboutWindow(); });
        }
        After(t0 + cycles * 1.6 + 1.2, ^{
          std::fprintf(stderr, "AUTO_MOTE_TERMINATE cycles=%ld\n", cycles);
          [NSApp terminate:nil];
        });
        return;
    }

    if (std::strcmp(mode, "reuse") == 0) {
        // 连续打开两次：修复后应复用同一窗口（about_count==1），随后关闭并退出。
        After(t0, ^{
          TriggerAboutMenu();
          std::fprintf(stderr, "REUSE_OPEN_1 about_count=%ld\n", (long)AboutWindowCount());
        });
        After(t0 + 0.8, ^{
          TriggerAboutMenu();
          std::fprintf(stderr, "REUSE_OPEN_2 about_count=%ld\n", (long)AboutWindowCount());
        });
        After(t0 + 1.8, ^{ CloseTopAboutWindow(); });
        After(t0 + 2.8, ^{
          std::fprintf(stderr, "AUTO_MOTE_TERMINATE reuse\n");
          [NSApp terminate:nil];
        });
        return;
    }

    std::fprintf(stderr, "AUTO_ABOUT_MODE_UNKNOWN %s\n", mode);
}

__attribute__((constructor)) static void InstallAcceptInject() {
    Method activate_original = class_getInstanceMethod(
        [NSApplication class], @selector(activateIgnoringOtherApps:));
    Method activate_replacement = class_getInstanceMethod(
        [NSApplication class], @selector(fns_accept_activateIgnoringOtherApps:));
    method_exchangeImplementations(activate_original, activate_replacement);

    Method alert_original = class_getInstanceMethod([NSAlert class], @selector(runModal));
    Method alert_replacement = class_getInstanceMethod(
        [NSAlert class], @selector(fns_accept_runModal));
    method_exchangeImplementations(alert_original, alert_replacement);

    ScheduleAboutAutomation();
}
