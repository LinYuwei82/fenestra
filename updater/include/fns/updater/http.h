#pragma once

#include <cstddef>
#include <expected>
#include <memory>
#include <span>
#include <stop_token>
#include <string_view>

#include "fns/kernel/http_transport.h"
#include "fns/updater/error.h"

namespace fns::updater {

// 传输类型复用 kernel 公共层（fns_http 内的三平台系统实现），本层只做错误面映射：
// 更新模块对外一律暴露 UpdateError。
using HttpResponse = fns::kernel::HttpResponse;
using HttpChunkSink = fns::kernel::HttpChunkSink;

// 更新模块用到的最小网络面：取清单＋流式下包。测试注入 Fake，生产走系统实现。
class HttpClient {
   public:
    virtual ~HttpClient() = default;

    virtual std::expected<HttpResponse, UpdateError> get(std::string_view url) = 0;

    // 流式 GET，每读到一块调用一次 sink。契约（各平台实现与退回实现同一口径）：
    //   • 只在确认 200 后交付；非 200 不交付任何块，直接返回 HttpStatus；
    //   • sink 返回 false 或块间命中 stop ⇒ 以 Cancelled 结束，取消后不得再调用 sink；
    //   • 服务端截断必须报错，禁止把「已交付的块」当完整包。
    // 默认实现退回 get()，把完整响应体作为单块交付（Fake 只需实现 get）。
    virtual std::expected<void, UpdateError> get_stream(std::string_view url,
                                                       const HttpChunkSink& sink,
                                                       std::stop_token stop = {}) {
        if (stop.stop_requested()) {
            return std::unexpected(UpdateError::Cancelled);
        }
        auto response = get(url);
        if (!response) {
            return std::unexpected(response.error());
        }
        if (stop.stop_requested()) {
            return std::unexpected(UpdateError::Cancelled);
        }
        if (response->status != 200) {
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
