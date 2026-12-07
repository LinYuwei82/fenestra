#include "fns/kernel/http_transport.h"

// macOS：系统 NSURLSession 实现（#9 WP2 自 updater/src/http_apple.mm 迁入并扩容）。
// TLS 由系统提供，框架不携带证书栈。
#ifdef __APPLE__

#import <Foundation/Foundation.h>

#include <dispatch/dispatch.h>

#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace fns::kernel {
namespace {

NSString* to_ns_string(std::string_view text) {
    return [[NSString alloc] initWithBytes:text.data()
                                    length:text.size()
                                  encoding:NSUTF8StringEncoding];
}

std::string ns_to_utf8(NSString* text) {
    if (text == nil) {
        return {};
    }
    const char* utf8 = [text UTF8String];
    return utf8 == nullptr ? std::string{} : std::string(utf8);
}

// 请求级重定向/头采集上下文。ObjC 类必须在全局作用域声明，故上下文同为全局。
}  // namespace
}  // namespace fns::kernel

// 单一委托同时服务 send（体采集＋上限闸门）与 stream（sink 交付）两路，
// 并按请求裁决重定向：manual_redirects＝completionHandler(nil) 停在 3xx。
struct FnsHttpState {
    const fns::kernel::HttpChunkSink* sink = nullptr;
    std::stop_token stop;
    bool cancelled = false;
    bool failed = false;
    bool rejected = false;  // 流式非 2xx 零交付闸门命中。
    bool deliver_only_2xx = false;
    bool truncated = false;
    int status = 0;
    std::size_t max_bytes = 0;
    std::size_t received = 0;
    std::vector<fns::kernel::HttpHeaderEntry>* headers = nullptr;
    // 响应头回调：状态码与响应头确定后、任何体块交付前触发一次（重定向逐跳各一次）。
    const fns::kernel::HttpHeadSink* on_head = nullptr;
    bool head_fired = false;
    bool manual_redirects = false;
    std::string body;  // send 路径的采集缓冲。
};

@interface FnsHttpDelegate : NSObject <NSURLSessionDataDelegate>
@property(nonatomic, assign) FnsHttpState* state;
// done 由调用栈上的信号量保活，委托只持非拥有引用。
@property(nonatomic, assign) dispatch_semaphore_t done;
@end

@implementation FnsHttpDelegate

- (void)URLSession:(NSURLSession*)session
                    task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response
                    newRequest:(NSURLRequest*)request
             completionHandler:(void (^)(NSURLRequest*))completionHandler {
    (void)session;
    (void)task;
    FnsHttpState* state = self.state;
    if (state != nullptr && state->manual_redirects) {
        // 停在 3xx：把重定向响应当最终响应交付（URLSession 语义＝传 nil 即完成）。
        // 头采集在 didReceiveResponse 已完成，此处不得再清。
        completionHandler(nil);
        return;
    }
    completionHandler(request);
}

- (void)URLSession:(NSURLSession*)session
              dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveResponse:(NSURLResponse*)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler {
    (void)session;
    (void)dataTask;
    FnsHttpState* state = self.state;
    if (state != nullptr && [response isKindOfClass:[NSHTTPURLResponse class]]) {
        NSHTTPURLResponse* http = (NSHTTPURLResponse*)response;
        state->status = static_cast<int>(http.statusCode);
        if (state->headers != nullptr) {
            state->headers->clear();
            for (NSString* name in http.allHeaderFields) {
                state->headers->push_back({fns::kernel::ns_to_utf8(name),
                                           fns::kernel::ns_to_utf8(
                                               [http.allHeaderFields objectForKey:name])});
            }
        }
        if (state->on_head != nullptr && state->headers != nullptr && !state->head_fired) {
            state->head_fired = true;
            (*state->on_head)(state->status, *state->headers);
        }
        if (state->deliver_only_2xx && (state->status < 200 || state->status > 299)) {
            // 流式契约：非 2xx 一个块都不交付，Cancel 后 didReceiveData 不再回调。
            state->rejected = true;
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
    FnsHttpState* state = self.state;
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
    std::size_t accepted = data.length;
    if (state->max_bytes != 0 && state->received + accepted > state->max_bytes) {
        accepted = state->max_bytes - state->received;
        state->truncated = true;
    }
    state->received += accepted;
    const std::span<const std::byte> chunk(reinterpret_cast<const std::byte*>(data.bytes),
                                           accepted);
    bool deliver = true;
    if (state->sink != nullptr) {
        deliver = (*state->sink)(chunk);
    } else {
        state->body.append(reinterpret_cast<const char*>(data.bytes), accepted);
    }
    if (!deliver) {
        state->cancelled = true;
        [dataTask cancel];
        return;
    }
    if (state->truncated) {
        state->cancelled = false;  // 上限即停不是取消。
        [dataTask cancel];
    }
}

- (void)URLSession:(NSURLSession*)session
                    task:(NSURLSessionTask*)task
    didCompleteWithError:(NSError*)error {
    (void)session;
    (void)task;
    FnsHttpState* state = self.state;
    const bool intentional_stop =
        state != nullptr && (state->cancelled || state->rejected || state->truncated);
    if (error != nil && !intentional_stop) {
        state->failed = true;
    }
    dispatch_semaphore_signal(self.done);
}

@end

namespace fns::kernel {
namespace {

// NSURLSession 同步实现：completion/delegate 回调 + 信号量等待。
// send 是同步接口，会阻塞调用线程——禁止在主线程调用，以免冻结 UI。
class AppleHttpTransport final : public HttpTransport {
   public:
    std::expected<HttpResponse, HttpError> send(const HttpRequest& request) override {
        HttpResponse response;
        FnsHttpState state;
        state.headers = &response.headers;
        state.max_bytes = request.max_response_bytes;
        state.manual_redirects = request.max_redirects <= 0;
        auto done = run(request, &state);
        if (!done) {
            return std::unexpected(done.error());
        }
        response.status = state.status;
        response.body = std::move(state.body);
        response.truncated = state.truncated;
        return response;
    }

    std::expected<int, HttpError> stream(const HttpRequest& request, const HttpChunkSink& sink,
                                        std::stop_token stop,
                                        const HttpHeadSink& on_head) override {
        std::vector<fns::kernel::HttpHeaderEntry> headers;
        FnsHttpState state;
        state.sink = &sink;
        state.stop = stop;
        state.deliver_only_2xx = true;
        // 头采集只为 on_head 服务；无回调时保持原样不采集。
        state.headers = on_head ? &headers : nullptr;
        state.on_head = on_head ? &on_head : nullptr;
        // 下载路径恒自动跟随（适配层保证 max_redirects>0），上限由系统自限。
        state.manual_redirects = false;
        auto done = run(request, &state);
        if (!done) {
            return std::unexpected(done.error());
        }
        return state.status;
    }

   private:
    std::expected<void, HttpError> run(const HttpRequest& request, FnsHttpState* state) {
        @autoreleasepool {
            NSURL* target = [NSURL URLWithString:to_ns_string(request.url)];
            if (target == nil) {
                return std::unexpected(HttpError::Network);
            }

            const int timeout_seconds =
                request.timeout_ms > 0 ? (request.timeout_ms + 999) / 1000 : 30;
            NSURLSessionConfiguration* config =
                [NSURLSessionConfiguration defaultSessionConfiguration];
            config.timeoutIntervalForRequest = timeout_seconds;
            config.timeoutIntervalForResource = timeout_seconds + 15;
            config.HTTPAdditionalHeaders = @{@"User-Agent" : to_ns_string(request.user_agent)};

            NSOperationQueue* queue = [[NSOperationQueue alloc] init];
            queue.maxConcurrentOperationCount = 1;
            dispatch_semaphore_t done = dispatch_semaphore_create(0);
            FnsHttpDelegate* delegate = [[FnsHttpDelegate alloc] init];
            delegate.state = state;
            delegate.done = done;
            NSURLSession* session = [NSURLSession sessionWithConfiguration:config
                                                                  delegate:delegate
                                                             delegateQueue:queue];

            NSMutableURLRequest* ns_request =
                [NSMutableURLRequest requestWithURL:target
                                        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                    timeoutInterval:timeout_seconds];
            const std::string method = request.method.empty() ? "GET" : request.method;
            ns_request.HTTPMethod = to_ns_string(method);
            if (method != "GET" && method != "HEAD") {
                ns_request.HTTPBody =
                    request.body.empty()
                        ? nil
                        : [NSData dataWithBytes:request.body.data() length:request.body.size()];
            }
            for (const auto& header : request.headers) {
                // 追加语义：同名多值用,拼接由调用方自律；这里逐条 set 与 curl/winhttp 对齐。
                [ns_request setValue:to_ns_string(header.value)
                        forHTTPHeaderField:to_ns_string(header.name)];
            }

            NSURLSessionDataTask* task = [session dataTaskWithRequest:ns_request];
            [task resume];
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
            [session finishTasksAndInvalidate];
            delegate.state = nullptr;

            if (state->cancelled) {
                return std::unexpected(HttpError::Cancelled);
            }
            if (state->failed) {
                return std::unexpected(HttpError::Network);
            }
            return {};
        }
    }
};

}  // namespace

std::unique_ptr<HttpTransport> make_system_http_transport() {
    return std::make_unique<AppleHttpTransport>();
}

}  // namespace fns::kernel

#endif  // __APPLE__
