#include "fns/updater/http.h"

// macOS：系统 NSURLSession 实现。TLS 由系统提供，框架不携带证书栈。
#ifdef __APPLE__

#import <Foundation/Foundation.h>

#include <dispatch/dispatch.h>

#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <utility>

// 流式读取上下文：由 get_stream 栈上持有，等待完成期间地址稳定。
// ObjC 类必须在全局作用域，因此上下文定义也放在全局作用域。
struct StreamState {
    const fns::updater::HttpChunkSink* sink = nullptr;
    std::stop_token stop;
    bool cancelled = false;
    bool failed = false;
    // 流式契约闸门：非 200 在 didReceiveResponse 即 Cancel，块一个不进 sink（见 http.h）。
    bool rejected = false;
    int status = 0;
};

// ObjC 声明必须在全局作用域——clang 禁止 namespace 内出现 @interface/@implementation。
@interface FnsStreamDelegate : NSObject <NSURLSessionDataDelegate>
@property(nonatomic, assign) StreamState* state;
// done 由 get_stream 的栈变量保活，委托只持非拥有引用。
@property(nonatomic, assign) dispatch_semaphore_t done;
@end

@implementation FnsStreamDelegate

- (void)URLSession:(NSURLSession*)session
              dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveResponse:(NSURLResponse*)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler {
    (void)session;
    (void)dataTask;
    if (self.state != nullptr && [response isKindOfClass:[NSHTTPURLResponse class]]) {
        self.state->status = static_cast<int>(((NSHTTPURLResponse*)response).statusCode);
        if (self.state->status != 200) {
            // 流式契约：非 200 一个块都不交付，Cancel 后 didReceiveData 不再回调。
            self.state->rejected = true;
            completionHandler(NSURLSessionResponseCancel);
            return;
        }
    }
    completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveData:(NSData*)data {
    (void)session;
    StreamState* state = self.state;
    if (state == nullptr) {
        return;
    }
    if (state->stop.stop_requested()) {
        state->cancelled = true;
        [dataTask cancel];
        return;
    }
    if (data.length == 0) {
        return;
    }
    const std::span<const std::byte> chunk(reinterpret_cast<const std::byte*>(data.bytes),
                                           data.length);
    if (!(*state->sink)(chunk)) {
        state->cancelled = true;
        [dataTask cancel];
    }
}

- (void)URLSession:(NSURLSession*)session
                    task:(NSURLSessionTask*)task
    didCompleteWithError:(NSError*)error {
    (void)session;
    (void)task;
    if (error != nil && self.state != nullptr && !self.state->cancelled) {
        self.state->failed = true;
    }
    dispatch_semaphore_signal(self.done);
}

@end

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

    // 流式 GET：NSURLSessionDataDelegate 每收到一块数据即回调 sink。
    std::expected<void, UpdateError> get_stream(std::string_view url, const HttpChunkSink& sink,
                                                std::stop_token stop) override {
        @autoreleasepool {
            NSURL* target = [NSURL URLWithString:to_ns_string(url)];
            if (target == nil) {
                return std::unexpected(UpdateError::Network);
            }

            StreamState state;
            state.sink = &sink;
            state.stop = stop;

            dispatch_semaphore_t done = dispatch_semaphore_create(0);
            FnsStreamDelegate* delegate = [[FnsStreamDelegate alloc] init];
            delegate.state = &state;
            delegate.done = done;

            NSURLSessionConfiguration* config =
                [NSURLSessionConfiguration defaultSessionConfiguration];
            config.timeoutIntervalForRequest = 15;
            config.timeoutIntervalForResource = 30;
            NSOperationQueue* queue = [[NSOperationQueue alloc] init];
            queue.maxConcurrentOperationCount = 1;
            NSURLSession* session = [NSURLSession sessionWithConfiguration:config
                                                                  delegate:delegate
                                                             delegateQueue:queue];

            NSMutableURLRequest* request =
                [NSMutableURLRequest requestWithURL:target
                                        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                    timeoutInterval:15];
            request.HTTPMethod = @"GET";
            NSURLSessionDataTask* task = [session dataTaskWithRequest:request];
            [task resume];
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
            [session finishTasksAndInvalidate];
            delegate.state = nullptr;

            if (state.cancelled || stop.stop_requested()) {
                return std::unexpected(UpdateError::Cancelled);
            }
            if (state.rejected) {
                // Cancel 闸门会在 didCompleteWithError 里带 NSURLErrorCancelled，
                // 先于 failed 判定，非 200 才稳定映射 HttpStatus 而非 Network。
                return std::unexpected(UpdateError::HttpStatus);
            }
            if (state.failed) {
                return std::unexpected(UpdateError::Network);
            }
            if (state.status != 200) {
                return std::unexpected(UpdateError::HttpStatus);
            }
            return {};
        }
    }
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() {
    return std::make_unique<AppleHttpClient>();
}

}  // namespace fns::updater

#endif  // __APPLE__
