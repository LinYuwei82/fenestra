// macOS 深链接：承接 LaunchServices 以 AppleEvent 投递的 kAEGetURL。
// 本文件按 MRC 编译（未启用 -fobjc-arc）：target/delegate 是进程级单例（有意
// 不释放），回调始终在主线程，不跨线程持有 Objective-C 对象。
#import "cocoa_deeplink.h"

#import <Cocoa/Cocoa.h>

#import "cocoa_app_terminate.h"

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

@class FnsUrlEventTarget;
@class FnsApplicationDelegate;

namespace fns::kernel::cocoa_detail {
namespace {

// NSAppleEventManager 只支持 target/selector 形式，回调经文件级桥接转交。
std::function<void(std::string_view)>& deep_link_callback() {
    static std::function<void(std::string_view)> callback;
    return callback;
}

FnsUrlEventTarget*& url_target() {
    static FnsUrlEventTarget* target = nil;
    return target;
}

std::function<void(std::vector<std::string>)>& file_open_callback() {
    static std::function<void(std::vector<std::string>)> callback;
    return callback;
}

// NSApplication.delegate 是弱引用，必须由文件级变量强持有。
FnsApplicationDelegate*& file_open_delegate() {
    static FnsApplicationDelegate* delegate = nil;
    return delegate;
}

void collect_open_paths(NSArray<NSString*>* filenames, std::vector<std::string>& paths) {
    if (filenames == nil) {
        return;
    }
    for (NSString* filename in filenames) {
        if (filename.length == 0) {
            continue;
        }
        const char* utf8 = filename.fileSystemRepresentation;
        if (utf8 != nullptr) {
            paths.emplace_back(utf8);
        }
    }
}

}  // namespace
}  // namespace fns::kernel::cocoa_detail

// 承接 kAEGetURL：系统把深链接作为 AppleEvent 投递给已运行的应用。
@interface FnsUrlEventTarget : NSObject
- (void)handleGetURL:(NSAppleEventDescriptor*)event
      withReplyEvent:(NSAppleEventDescriptor*)replyEvent;
@end

@implementation FnsUrlEventTarget
- (void)handleGetURL:(NSAppleEventDescriptor*)event
      withReplyEvent:(NSAppleEventDescriptor*)replyEvent {
    (void)replyEvent;
    NSAppleEventDescriptor* descriptor = [event paramDescriptorForKeyword:keyDirectObject];
    NSString* url = descriptor != nil ? [descriptor stringValue] : nil;
    if (url == nil) {
        return;
    }
    const char* utf8 = url.UTF8String;
    if (utf8 == nullptr) {
        return;
    }
    auto& callback = fns::kernel::cocoa_detail::deep_link_callback();
    if (callback) {
        callback(std::string_view(utf8));
    }
}
@end

// 承接 kAEOpenDocuments：NSApplication 在 finishLaunching 时会安装自己的 odoc
// AppleEvent 处理器并转投 delegate，直接向 NSAppleEventManager 注册会被覆盖，
// 因此文件打开走 NSApplicationDelegate（kAEGetURL 深链接仍走 AppleEvent 处理器）。
@interface FnsApplicationDelegate : NSObject <NSApplicationDelegate>
@end

@implementation FnsApplicationDelegate

// 本 delegate 会替换 NSApp.delegate（见 install_file_open_target），因此应用
// 退出拦截必须走进程级共享状态，不能依赖 CocoaPlatform 的 FnsAppDelegate。
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    (void)sender;
    return fns::kernel::cocoa_detail::should_terminate_app() ? NSTerminateNow
                                                             : NSTerminateCancel;
}

- (void)application:(NSApplication*)sender openFiles:(NSArray<NSString*>*)filenames {
    (void)sender;
    std::vector<std::string> paths;
    fns::kernel::cocoa_detail::collect_open_paths(filenames, paths);
    auto& callback = fns::kernel::cocoa_detail::file_open_callback();
    if (callback && !paths.empty()) {
        callback(std::move(paths));
    }
    // 必须回执成功，否则系统会再弹“无法打开文档”的默认错误面板。
    [NSApp replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (BOOL)application:(NSApplication*)sender openFile:(NSString*)filename {
    (void)sender;
    std::vector<std::string> paths;
    fns::kernel::cocoa_detail::collect_open_paths(@[ filename ], paths);
    auto& callback = fns::kernel::cocoa_detail::file_open_callback();
    if (callback && !paths.empty()) {
        callback(std::move(paths));
    }
    [NSApp replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
    return YES;
}
@end

namespace fns::kernel::cocoa_detail {

Status install_deep_link_target(std::string_view scheme,
                                std::function<void(std::string_view)> handler) {
    if (scheme.empty() || !handler) {
        return Status::InvalidArgument;
    }
    const std::string prefix = std::string(scheme) + "://";
    deep_link_callback() = [prefix, handler = std::move(handler)](std::string_view url) {
        if (url.size() < prefix.size()) {
            return;
        }
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            const char left = url[i] >= 'A' && url[i] <= 'Z'
                                  ? static_cast<char>(url[i] - 'A' + 'a')
                                  : url[i];
            const char right = prefix[i] >= 'A' && prefix[i] <= 'Z'
                                   ? static_cast<char>(prefix[i] - 'A' + 'a')
                                   : prefix[i];
            if (left != right) {
                return;
            }
        }
        handler(url);
    };
    @autoreleasepool {
        if (url_target() == nil) {
            url_target() = [[FnsUrlEventTarget alloc] init];
        }
        [[NSAppleEventManager sharedAppleEventManager]
            setEventHandler:url_target()
                andSelector:@selector(handleGetURL:withReplyEvent:)
              forEventClass:kInternetEventClass
                 andEventID:kAEGetURL];
    }
    return Status::Ok;
}

void uninstall_deep_link_target() {
    if (url_target() != nil) {
        [[NSAppleEventManager sharedAppleEventManager]
            removeEventHandlerForEventClass:kInternetEventClass
                                  andEventID:kAEGetURL];
        url_target() = nil;
    }
    deep_link_callback() = nullptr;
}

Status install_file_open_target(std::function<void(std::vector<std::string>)> handler) {
    if (!handler) {
        return Status::InvalidArgument;
    }
    file_open_callback() = std::move(handler);
    @autoreleasepool {
        if (file_open_delegate() == nil) {
            file_open_delegate() = [[FnsApplicationDelegate alloc] init];
        }
        NSApplication* application = [NSApplication sharedApplication];
        if (application.delegate != file_open_delegate()) {
            application.delegate = file_open_delegate();
        }
    }
    return Status::Ok;
}

void uninstall_file_open_target() {
    @autoreleasepool {
        NSApplication* application = [NSApplication sharedApplication];
        if (file_open_delegate() != nil && application.delegate == file_open_delegate()) {
            application.delegate = nil;
        }
        file_open_delegate() = nil;
    }
    file_open_callback() = nullptr;
}

}  // namespace fns::kernel::cocoa_detail
