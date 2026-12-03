#include "cocoa_app_delegate.h"

#include <dispatch/dispatch.h>

#include "cocoa_app_terminate.h"

@implementation FnsAppDelegate

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    (void)sender;
    // 兜底路径：无输入法辅助窗口干扰时 NSApp 会走这里。主路径是下面的
    // 显式检查；两者语义一致，先到先得（terminate 幂等）。
    if (!self.exit_on_last_window_closed) {
        return NO;
    }
    // 窗口关闭拦截已在 windowShouldClose 里完成确认，这里的终止不再重复
    // 询问；放行一次。
    fns::kernel::cocoa_detail::allow_next_terminate();
    return YES;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    (void)sender;
    return fns::kernel::cocoa_detail::should_terminate_app() ? NSTerminateNow : NSTerminateCancel;
}

// 可见且非输入法辅助窗口（TUINSWindow 前缀；Apple 私有注入类，无公开 API
// 区分，社区通行做法按前缀过滤）才计入「真窗口」。
static BOOL fns_has_real_visible_window(NSApplication* app) {
    for (NSWindow* w in app.windows) {
        if (!w.isVisible) {
            continue;
        }
        NSString* cls = NSStringFromClass([w class]);
        if ([cls hasPrefix:@"TUINS"] || [cls hasPrefix:@"TIInput"]) {
            continue;
        }
        return YES;
    }
    return NO;
}

- (void)install_will_close_observer {
    __weak FnsAppDelegate* weakSelf = self;
    NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
    self.will_close_observer =
        [nc addObserverForName:NSWindowWillCloseNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification* note) {
                      (void)note;
                      dispatch_async(dispatch_get_main_queue(), ^{
                        FnsAppDelegate* strongSelf = weakSelf;
                        if (strongSelf == nil || !strongSelf.exit_on_last_window_closed) {
                            return;
                        }
                        if (fns_has_real_visible_window([NSApplication sharedApplication])) {
                            return;
                        }
                        // 最后窗口已关闭：窗口关闭拦截已完成确认，这里直接放行
                        // 终止，不能再走一次应用退出确认（此时也没有页面可询问）。
                        fns::kernel::cocoa_detail::allow_next_terminate();
                        [[NSApplication sharedApplication] terminate:nil];
                      });
                    }];
}

@end
