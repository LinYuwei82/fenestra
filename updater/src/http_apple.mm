#include "fns/updater/http.h"

// macOS：系统 NSURLSession 实现。TLS 由系统提供，框架不携带证书栈。
#ifdef __APPLE__

#import <Foundation/Foundation.h>

#include <dispatch/dispatch.h>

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
                [NSMutableURLRequest requestWithURL:target cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                      timeoutInterval:15];
            request.HTTPMethod = @"GET";

            dispatch_semaphore_t done = dispatch_semaphore_create(0);
            __block NSData* body_data = nil;
            __block NSURLResponse* url_response = nil;
            __block NSError* transport_error = nil;

            NSURLSessionDataTask* task =
                [session dataTaskWithRequest:request
                           completionHandler:^(NSData* data, NSURLResponse* response,
                                               NSError* error) {
                             body_data = data;
                             url_response = response;
                             transport_error = error;
                             dispatch_semaphore_signal(done);
                           }];
            [task resume];
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
            [session invalidateAndCancel];

            if (transport_error != nil && body_data == nil) {
                return std::unexpected(UpdateError::Network);
            }
            HttpResponse response;
            if (url_response != nil &&
                [url_response isKindOfClass:[NSHTTPURLResponse class]]) {
                response.status = static_cast<int>(
                    reinterpret_cast<NSHTTPURLResponse*>(url_response).statusCode);
            }
            if (body_data != nil && body_data.length > 0) {
                response.body.assign(reinterpret_cast<const char*>(body_data.bytes),
                                     body_data.length);
            }
            return response;
        }
    }
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() {
    return std::make_unique<AppleHttpClient>();
}

}  // namespace fns::updater

#endif  // __APPLE__
