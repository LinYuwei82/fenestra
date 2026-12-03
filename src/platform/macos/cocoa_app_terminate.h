// 应用级退出拦截的进程级状态。
//
// macOS 的 NSApplicationDelegate 会被替换：启用文件打开事件
// （cocoa_deeplink.mm 的 FnsApplicationDelegate）后，NSApp.delegate 不再是
// CocoaPlatform 安装的 FnsAppDelegate。退出拦截若挂在某个 delegate 实例上，
// 会在 delegate 被替换后静默失效（Cmd+Q 直接退出，无确认）。
// 因此拦截状态与具体 delegate 解耦，由本组函数统一持有，两个 delegate 的
// applicationShouldTerminate: 都走同一判定。
#pragma once

#import <Cocoa/Cocoa.h>

namespace fns::kernel::cocoa_detail {

// armed 时用户发起的终止被悬置并回调 handler；handler 返回 YES 表示本次
// 直接放行，NO 表示拦截（用户取消或等待异步确认）。handler 为空表示解除拦截。
void set_quit_request_handler(bool armed, BOOL (^handler)(void));

// 放行下一次系统终止（内部终止：最后一个窗口关闭已由窗口关闭拦截确认）。
// 只消费一次，避免二次询问。
void allow_next_terminate();

// 统一判定：YES 放行终止；NO 表示已拦截（handler 可能已回调）。
BOOL should_terminate_app();

}  // namespace fns::kernel::cocoa_detail
