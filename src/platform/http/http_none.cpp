#include "fns/kernel/http_transport.h"

// 无系统实现时的占位（#9 WP2 自 updater/src/http_none.cpp 迁入）：
// Linux 缺 libcurl 等场景，显式 UnsupportedPlatform 而不是静默失败。
#if !defined(_WIN32) && !defined(__APPLE__)

#include <memory>

namespace fns::kernel {
namespace {

class UnsupportedHttpTransport final : public HttpTransport {
   public:
    std::expected<HttpResponse, HttpError> send(const HttpRequest& /*request*/) override {
        return std::unexpected(HttpError::UnsupportedPlatform);
    }

    std::expected<int, HttpError> stream(const HttpRequest& /*request*/, const HttpChunkSink& sink,
                                         std::stop_token stop,
                                         const HttpHeadSink& on_head) override {
        (void)sink;
        (void)stop;
        (void)on_head;
        return std::unexpected(HttpError::UnsupportedPlatform);
    }
};

}  // namespace

std::unique_ptr<HttpTransport> make_system_http_transport() {
    return std::make_unique<UnsupportedHttpTransport>();
}

}  // namespace fns::kernel

#endif  // !_WIN32 && !__APPLE__
