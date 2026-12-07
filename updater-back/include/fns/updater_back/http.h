#pragma once

#include <expected>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>

#include "fns/kernel/http_transport.h"
#include "fns/updater_back/error.h"

namespace fns::updater_back {

// #9 WP2：响应/接收器类型别名转发 kernel 公共传输层（字段顺序保持 status/body 在前，
// 既有聚合构造与 Fake 不破）。抽象类仍属 updater：错误面是 UpdateError，
// 系统实现＝对 fns::kernel::HttpTransport 的适配（updater-back/src/http_system.cpp）。
using HttpResponse = fns::kernel::HttpResponse;
using HttpChunkSink = fns::kernel::HttpChunkSink;

// 网络抽象；测试用 Fake 实现，生产走系统 API。
class HttpClient {
   public:
    virtual ~HttpClient() = default;
    virtual std::expected<HttpResponse, UpdateError> get(std::string_view url) = 0;

    // 流式 GET：每读到一块（沿用网络库缓冲区，约 8–64 KB）调用一次 sink。
    // 契约（各平台实现与默认退回同一口径，由 http_stream_test 钉住）：
    //   • sink 只在确认 200 后被调用；非 200 不交付任何块，直接返回 HttpStatus；
    //   • stop 只在块之间检查：sink 返回 false 或块间命中 stop 即以 Cancelled
    //     结束，取消之后不得再调用 sink；
    //   • 服务端截断（连接掐断、body 不足）必须报错，禁止"已交付块够用"当成功。
    // 默认实现退回 get()，将完整响应体作为单块交付。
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
        const std::span<const std::byte> bytes(
            reinterpret_cast<const std::byte*>(response->body.data()), response->body.size());
        if (!sink(bytes)) {
            return std::unexpected(UpdateError::Cancelled);
        }
        return {};
    }
};

// 系统实现：对 kernel 公共传输层的适配（Windows WinHTTP／macOS NSURLSession／
// Linux libcurl，缺失时 UnsupportedPlatform 占位）。UA 与重定向自动跟随保持抽取前口径。
std::unique_ptr<HttpClient> make_system_http_client();

}  // namespace fns::updater_back
