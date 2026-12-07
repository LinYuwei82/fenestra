// 清单来源的两个实现：HTTP（生产）与固定文本（演练／用例）。二者对上层完全同形，
// 因此「注入本地语料」不改变验签先于解析的顺序。
#include <string>
#include <utility>
#include <vector>

#include "fns/updater/feed.h"

namespace fns::updater {
namespace {

// 响应→清单文本：取数错误原样透传，非 200 一律 HttpStatus。无头与带头两条重载共用。
std::expected<std::string, UpdateError> to_feed_text(
    std::expected<HttpResponse, UpdateError>&& response) {
    if (!response) {
        return std::unexpected(response.error());
    }
    // 清单地址必须是 200：3xx 由传输层自动跟随后给出终态，404／5xx 一律不进入解析。
    if (response->status != 200) {
        return std::unexpected(UpdateError::HttpStatus);
    }
    return std::move(response->body);
}

class HttpFeedSource final : public FeedSource {
   public:
    HttpFeedSource(std::shared_ptr<HttpClient> client, std::string feed_url,
                   std::vector<HttpHeaderEntry> static_headers, AuthChallenge auth)
        : client_(client ? std::move(client) : make_system_http_client()),
          feed_url_(std::move(feed_url)),
          static_headers_(std::move(static_headers)),
          auth_(std::move(auth)) {}

    std::expected<std::string, UpdateError> fetch() override {
        // 未登记凭据＝不经过组装，逐字走旧的无头 get()：默认档的行为面因此与改造前一致。
        // 登记了凭据才组装并走带头重载；这里不判 HTTPS 前缀（源不知道档位，门在 AutoUpdater）。
        if (static_headers_.empty() && !auth_) {
            return to_feed_text(client_->get(feed_url_));
        }
        std::vector<HttpHeaderEntry> headers;
        if (!compose_request_headers(feed_url_, static_headers_, auth_, headers)) {
            return std::unexpected(UpdateError::AuthFailed);
        }
        return to_feed_text(client_->get(feed_url_, headers));
    }

   private:
    std::shared_ptr<HttpClient> client_;
    std::string feed_url_;
    std::vector<HttpHeaderEntry> static_headers_;
    AuthChallenge auth_;
};

class StaticFeedSource final : public FeedSource {
   public:
    explicit StaticFeedSource(std::string body) : body_(std::move(body)) {}

    std::expected<std::string, UpdateError> fetch() override { return body_; }

   private:
    std::string body_;
};

}  // namespace

std::shared_ptr<FeedSource> make_http_feed_source(std::shared_ptr<HttpClient> client,
                                                 std::string feed_url,
                                                 std::vector<HttpHeaderEntry> static_headers,
                                                 AuthChallenge auth) {
    return std::make_shared<HttpFeedSource>(std::move(client), std::move(feed_url),
                                            std::move(static_headers), std::move(auth));
}

std::shared_ptr<FeedSource> make_static_feed_source(std::string body) {
    return std::make_shared<StaticFeedSource>(std::move(body));
}

}  // namespace fns::updater
