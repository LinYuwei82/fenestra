#pragma once

#import <Cocoa/Cocoa.h>

// 最后一个窗口关闭后终止应用。不依赖 NSApplication 的隐式查询：中文输入法
// 可能注入不可见辅助窗口，因此显式观测 NSWindowWillCloseNotification，并在
// 下一个 runloop 排除辅助窗口后检查是否仍有真实可见窗口。
// 托盘常驻类应用可经 RuntimeConfig::exit_on_last_window_closed 关闭此语义。
@interface FnsAppDelegate : NSObject <NSApplicationDelegate>
@property(nonatomic) BOOL exit_on_last_window_closed;
@property(nonatomic, strong) id will_close_observer;

- (void)install_will_close_observer;
@end
