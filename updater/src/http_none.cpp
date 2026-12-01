#include "fns/updater/http.h"

#ifndef _WIN32

namespace fns::updater {
namespace {

// 非 Windows 平台没有系统 HTTP 实现；显式返回 UnsupportedPlatform 而不是静默失败。
class UnsupportedHttpClient final : public HttpClient {
public:
    std::expected<HttpResponse, UpdateError> get(std::string_view /*url*/) override {
        return std::unexpected(UpdateError::UnsupportedPlatform);
    }
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() {
    return std::make_unique<UnsupportedHttpClient>();
}

}  // namespace fns::updater

#endif  // !_WIN32
