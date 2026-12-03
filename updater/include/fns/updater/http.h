#pragma once

#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>

#include "fns/updater/error.h"

namespace fns::updater {

struct HttpResponse {
    int status = 0;
    std::string body;
};

// 流式响应块接收器：返回 false 表示调用方要求中止，流式读取以 Cancelled 结束。
using HttpChunkSink = std::function<bool(std::span<const std::byte> chunk)>;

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

// Windows 返回 WinHTTP 实现；其他平台返回始终报 UnsupportedPlatform 的实现。
std::unique_ptr<HttpClient> make_system_http_client();

}  // namespace fns::updater
