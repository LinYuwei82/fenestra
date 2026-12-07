// 清单来源的两个实现：HTTP（生产）与固定文本（演练／用例）。二者对上层完全同形，
// 因此「注入本地语料」不改变验签先于解析的顺序。
#include <string>
#include <utility>

#include "fns/updater/feed.h"

namespace fns::updater {
namespace {

class HttpFeedSource final : public FeedSource {
   public:
    HttpFeedSource(std::shared_ptr<HttpClient> client, std::string feed_url)
        : client_(client ? std::move(client) : make_system_http_client()),
          feed_url_(std::move(feed_url)) {}

    std::expected<std::string, UpdateError> fetch() override {
        auto response = client_->get(feed_url_);
        if (!response) {
            return std::unexpected(response.error());
        }
        // 清单地址必须是 200：3xx 由传输层自动跟随后给出终态，404／5xx 一律不进入解析。
        if (response->status != 200) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        return std::move(response->body);
    }

   private:
    std::shared_ptr<HttpClient> client_;
    std::string feed_url_;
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
                                                 std::string feed_url) {
    return std::make_shared<HttpFeedSource>(std::move(client), std::move(feed_url));
}

std::shared_ptr<FeedSource> make_static_feed_source(std::string body) {
    return std::make_shared<StaticFeedSource>(std::move(body));
}

}  // namespace fns::updater
