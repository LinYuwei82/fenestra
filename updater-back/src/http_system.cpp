// updater HttpClient → kernel HttpTransport 适配层（#9 WP2 抽取搬家）：
// 三平台系统实现已并入 fns::kernel（src/platform/http/），本 TU 只做错误映射与
// 「UA＝fenestra-updater/1.0、自动跟随≤20 跳」的抽取前行为还原。
#include <memory>
#include <string_view>
#include <utility>

#include "fns/kernel/http_transport.h"
#include "fns/updater_back/http.h"

namespace fns::updater_back {
namespace {

UpdateError map_error(fns::kernel::HttpError error) {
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

fns::kernel::HttpRequest base_request(std::string_view url) {
    fns::kernel::HttpRequest request;
    request.url = std::string(url);
    request.user_agent = "fenestra-updater/1.0";
    request.max_redirects = 20;  // 对齐抽取前 curl MAXREDIRS 20 的自动跟随口径。
    return request;
}

class SystemHttpClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        auto response = transport_->send(base_request(url));
        if (!response) {
            return std::unexpected(map_error(response.error()));
        }
        return std::move(*response);
    }

    std::expected<void, UpdateError> get_stream(std::string_view url, const HttpChunkSink& sink,
                                                std::stop_token stop) override {
        auto status = transport_->stream(base_request(url), sink, stop);
        if (!status) {
            return std::unexpected(map_error(status.error()));
        }
        if (*status != 200) {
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

}  // namespace fns::updater_back
