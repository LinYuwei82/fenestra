#pragma once

#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/http_transport.h"
#include "fns/updater/error.h"

namespace fns::updater {

// 传输类型复用 kernel 公共层（fns_http 内的三平台系统实现），本层只做错误面映射：
// 更新模块对外一律暴露 UpdateError。
using HttpResponse = fns::kernel::HttpResponse;
using HttpChunkSink = fns::kernel::HttpChunkSink;
using HttpHeaderEntry = fns::kernel::HttpHeaderEntry;
using HttpHeadSink = fns::kernel::HttpHeadSink;

// 一次流式取包所需的全部入参。Range 一类的条件请求头走 headers，不另开接口。
// 单参构造是为调用侧免写空字段（聚合初始化在 -Wmissing-field-initializers 下会报）。
struct StreamRequest {
    std::string url;
    std::vector<HttpHeaderEntry> headers;
    // 响应头回调（可空）：状态码确定后、首块交付前触发。断点续传据此区分
    // 206（区间被接受）／200（服务端忽略 Range）／416（偏移越界）。
    HttpHeadSink on_head;

    StreamRequest() = default;
    StreamRequest(std::string target) : url(std::move(target)) {}
};

// 鉴权回调（配置里的 AuthChallenge 即本类型）：取数前逐次询问本请求应附带的请求头。
// 返回 false＝否决本次请求（UpdateError::AuthFailed），请求根本不发起。
using AuthChallenge =
    std::function<bool(std::string_view url, std::vector<HttpHeaderEntry>& headers)>;

// 地址是否走 TLS。只按前缀判定（大小写不敏感）：本模块的 Simple 档用它挡明文分发，
// 不替代证书校验（那是平台传输层的事）。
bool url_is_https(std::string_view url) noexcept;

// 组装一次请求的头部：静态头在前，鉴权回调的动态头在后。回调否决＝false。
// 出参在返回 false 时不可使用（调用方直接报 AuthFailed，不发起请求）。
bool compose_request_headers(std::string_view url, const std::vector<HttpHeaderEntry>& static_headers,
                             const AuthChallenge& auth, std::vector<HttpHeaderEntry>& out);

// 更新模块用到的最小网络面：取清单＋流式下包。测试注入 Fake，生产走系统实现。
class HttpClient {
   public:
    virtual ~HttpClient() = default;

    virtual std::expected<HttpResponse, UpdateError> get(std::string_view url) = 0;

    // 带请求头的 GET（私有清单／鉴权头）。默认实现退回不带头的 get()，即头被丢弃——
    // 生产实现已覆写，走到默认分支的只会是没覆写的 Fake；需要断言「头真带上了」的用例必须覆写。
    virtual std::expected<HttpResponse, UpdateError> get(std::string_view url,
                                                          const std::vector<HttpHeaderEntry>& headers) {
        (void)headers;
        return get(url);
    }

    // 流式 GET，每读到一块调用一次 sink。契约（各平台实现与退回实现同一口径）：
    //   • 只在确认 2xx（含 206）后交付；非 2xx 不交付任何块，直接返回 HttpStatus；
    //   • on_head 在状态码确定后、该响应首块之前调用；自动跟随重定向时每跳一次，
    //     最后一次对应实际交付体的响应；
    //   • sink 返回 false 或块间命中 stop ⇒ 以 Cancelled 结束，取消后不得再调用 sink；
    //   • 服务端截断必须报错，禁止把「已交付的块」当完整包。
    // 默认实现退回 get()，把完整响应体作为单块交付（Fake 只需实现 get）。
    // 注意：退回路径无法携带请求头，故需要真实区间语义的 Fake 必须覆写本函数。
    virtual std::expected<void, UpdateError> get_stream(const StreamRequest& request,
                                                        const HttpChunkSink& sink,
                                                        std::stop_token stop = {}) {
        if (stop.stop_requested()) {
            return std::unexpected(UpdateError::Cancelled);
        }
        auto response = get(request.url);
        if (!response) {
            return std::unexpected(response.error());
        }
        if (stop.stop_requested()) {
            return std::unexpected(UpdateError::Cancelled);
        }
        if (request.on_head) {
            request.on_head(response->status, response->headers);
        }
        if (response->status < 200 || response->status > 299) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        if (response->body.empty()) {
            return {};
        }
        const std::span<const std::byte> bytes{
            reinterpret_cast<const std::byte*>(response->body.data()), response->body.size()};
        if (!sink(bytes)) {
            return std::unexpected(UpdateError::Cancelled);
        }
        return {};
    }
};

// 系统实现：对 kernel HttpTransport 的适配（WinHTTP／NSURLSession／libcurl，缺失时
// UnsupportedPlatform 占位）。UA 与自动跟随口径与 kernel 层默认一致。
std::unique_ptr<HttpClient> make_system_http_client();

}  // namespace fns::updater
