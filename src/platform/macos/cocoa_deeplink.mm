// macOS 深链接：承接 LaunchServices 以 AppleEvent 投递的 kAEGetURL。
#import "cocoa_deeplink.h"

#import <Cocoa/Cocoa.h>

#include <functional>
#include <string>
#include <string_view>
#include <utility>

@class FnsUrlEventTarget;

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

}  // namespace fns::kernel::cocoa_detail
