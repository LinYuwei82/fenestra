#include "fns/updater/http.h"

// macOS：系统 NSURLSession 实现。TLS 由系统提供，框架不携带证书栈。
#ifdef __APPLE__

#import <Foundation/Foundation.h>

#include <dispatch/dispatch.h>

#include <memory>
#include <string>
#include <utility>

namespace fns::updater {
namespace {

NSString* to_ns_string(std::string_view text) {
    return [[NSString alloc] initWithBytes:text.data()
                                    length:text.size()
                                  encoding:NSUTF8StringEncoding];
}

// NSURLSession 同步 GET：dataTask 完成回调 + 信号量等待。
// get 是同步接口，会阻塞调用线程——禁止在主线程调用，以免冻结 UI。
class AppleHttpClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        @autoreleasepool {
            NSURL* target = [NSURL URLWithString:to_ns_string(url)];
            if (target == nil) {
                return std::unexpected(UpdateError::Network);
            }
            NSURLSessionConfiguration* config =
                [NSURLSessionConfiguration defaultSessionConfiguration];
            // 连接 15s / 整体 30s，与 WinHTTP 的超时配置一致。
            config.timeoutIntervalForRequest = 15;
            config.timeoutIntervalForResource = 30;
            NSURLSession* session = [NSURLSession sessionWithConfiguration:config];

            NSMutableURLRequest* request =
                [NSMutableURLRequest requestWithURL:target
                                        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                    timeoutInterval:15];
            request.HTTPMethod = @"GET";

            dispatch_semaphore_t done = dispatch_semaphore_create(0);
            // 本文件按 ARC 编译：block 会 retain 捕获的 Objective-C 对象，
            // __block 变量也不再是 MRC 下的非持有语义。
            // 结果另经 shared_ptr 堆对象传递：invalidateAndCancel 会销毁 block
            // 及其捕获/__block 状态（completion signal 与 dispose 存在竞态，
            // Worker 线程唤醒慢时读到野指针——狗粮 mdpad 实测崩溃，
            // EXC_BAD_ACCESS at objc_msgSend$length）。堆对象不依赖 block
            // 生命周期；completion 线程就地取值（body 转 std::string），
            // get 线程只读 C++ 结果，不跨线程持有任何 Objective-C 对象。
            auto result = std::make_shared<std::expected<HttpResponse, UpdateError>>(
                std::unexpected(UpdateError::Network));

            NSURLSessionDataTask* task = [session
                dataTaskWithRequest:request
                  completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
                    HttpResponse value;
                    if (error != nil && data == nil) {
                        *result = std::unexpected(UpdateError::Network);
                    } else {
                        if (response != nil && [response isKindOfClass:[NSHTTPURLResponse class]]) {
                            value.status = static_cast<int>(
                                static_cast<NSHTTPURLResponse*>(response).statusCode);
                        }
                        if (data != nil && data.length > 0) {
                            value.body.assign(reinterpret_cast<const char*>(data.bytes),
                                              data.length);
                        }
                        *result = std::move(value);
                    }
                    dispatch_semaphore_signal(done);
                  }];
            [task resume];
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
            [session invalidateAndCancel];

            return *result;
        }
    }
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() {
    return std::make_unique<AppleHttpClient>();
}

}  // namespace fns::updater

#endif  // __APPLE__
