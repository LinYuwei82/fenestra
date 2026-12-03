#pragma once

#import <Cocoa/Cocoa.h>

// 窗口关闭拦截：armed 时 windowShouldClose 悬置关闭并回调一次；
// force_close 放行程序化 close()，避免二次进入拦截造成无限悬置。
@interface FnsWindowDelegate : NSObject <NSWindowDelegate>
@property(nonatomic) BOOL intercept;
@property(nonatomic) BOOL force_close;
@property(nonatomic, copy) void (^on_close_request)(void);
@property(nonatomic, copy) void (^on_focus)(void);
@end
