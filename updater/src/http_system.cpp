// v2 更新模块的 HttpClient → kernel HttpTransport 适配层：只做错误映射与
// 「取清单／下包所需的 UA＋自动跟随」口径，不复制传输实现。
#include <memory>
#include <string>
#include <utility>

#include "fns/kernel/http_transport.h"
#include "fns/updater/http.h"

namespace fns::updater {
namespace {

constexpr std::string_view kUserAgent = "fenestra-updater/2.0";
constexpr int kMaxRedirects = 20;  // 更新源常在 CDN／发行版跳转之后，跟随口径与 v1 抽取前一致。

UpdateError map_error(fns::kernel::HttpError error) noexcept {
    switch (error) {
        case fns::kernel::HttpError::Cancelled:
            return UpdateError::Cancelled;
        case fns::kernel::HttpError::UnsupportedPlatform:
            return UpdateError::UnsupportedPlatform;
        case fns::kernel::HttpError::Network:
            break;
    }
    return UpdateError::Network;
}

fns::kernel::HttpRequest make_request(std::string_view url,
                                      const std::vector<HttpHeaderEntry>& headers = {}) {
    fns::kernel::HttpRequest request;
    request.url = std::string(url);
    request.user_agent = std::string(kUserAgent);
    request.max_redirects = kMaxRedirects;
    // 条件请求头与鉴权头都走这一格追加；UA 仍由 make_request 单列，不混入。
    request.headers = headers;
    return request;
}

class SystemHttpClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        auto response = transport_->send(make_request(url));
        if (!response) {
            return std::unexpected(map_error(response.error()));
        }
        return std::move(*response);
    }

    std::expected<HttpResponse, UpdateError> get(std::string_view url,
                                                 const std::vector<HttpHeaderEntry>& headers) override {
        auto response = transport_->send(make_request(url, headers));
        if (!response) {
            return std::unexpected(map_error(response.error()));
        }
        return std::move(*response);
    }

    std::expected<void, UpdateError> get_stream(const StreamRequest& request,
                                                const HttpChunkSink& sink,
                                                std::stop_token stop) override {
        fns::kernel::HttpRequest outgoing = make_request(request.url);
        // 条件请求头（Range 等）原样追加；UA 仍由 make_request 单列。
        outgoing.headers = request.headers;
        auto status = transport_->stream(outgoing, sink, stop, request.on_head);
        if (!status) {
            return std::unexpected(map_error(status.error()));
        }
        // 非 2xx 交回调用方区分（416 与 404 的处置完全不同），不在适配层压成单一 HttpStatus。
        if (*status < 200 || *status > 299) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        return {};
    }

   private:
    std::unique_ptr<fns::kernel::HttpTransport> transport_ =
        fns::kernel::make_system_http_transport();
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() {
    return std::make_unique<SystemHttpClient>();
}

}  // namespace fns::updater
