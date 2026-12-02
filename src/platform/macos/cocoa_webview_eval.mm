#include "cocoa_webview.h"

#include <string>
#include <string_view>
#include <utility>

#include "cocoa_text.h"

namespace fns::kernel::detail {
namespace {

// JS 结果转 JSON 文本：NSNull / nil 统一为 null，不可序列化的值也退回 null。
std::string json_text(id value) {
    if (value == nil || [value isKindOfClass:[NSNull class]]) {
        return "null";
    }
    NSError* error = nil;
    NSData* data = [NSJSONSerialization dataWithJSONObject:value
                                                   options:NSJSONWritingFragmentsAllowed
                                                     error:&error];
    if (data == nil) {
        return "null";
    }
    return std::string(static_cast<const char*>(data.bytes), data.length);
}

}  // namespace

bool CocoaWebView::eval_with_result(std::string_view script, EvalCallback callback) {
    if (webview_ == nil || !callback) {
        return false;
    }
    @autoreleasepool {
        NSString* source = cocoa_detail::to_ns(script);
        EvalCallback retained = std::move(callback);
        if (@available(macOS 11.0, *)) {
            // callAsyncJavaScript 的函数体按 async 语义执行，会等待 Promise 兑现。
            NSString* body = [NSString stringWithFormat:@"return await (%@);", source];
            [webview_ callAsyncJavaScript:body
                arguments:@{}
                inFrame:nil
                inContentWorld:WKContentWorld.pageWorld
                completionHandler:^(id result, NSError* error) {
                  EvalResult value;
                  if (error != nil) {
                      value.ok = false;
                      value.error = cocoa_detail::to_utf8(error.localizedDescription);
                  } else {
                      value.ok = true;
                      value.value = json_text(result);
                  }
                  retained(value);
                }];
            return true;
        }
        [webview_ evaluateJavaScript:source
                   completionHandler:^(id result, NSError* error) {
                     EvalResult value;
                     if (error != nil) {
                         value.ok = false;
                         value.error = cocoa_detail::to_utf8(error.localizedDescription);
                     } else {
                         value.ok = true;
                         value.value = json_text(result);
                     }
                     retained(value);
                   }];
        return true;
    }
}

}  // namespace fns::kernel::detail
