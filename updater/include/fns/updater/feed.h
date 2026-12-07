#pragma once

#include <expected>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/http.h"

namespace fns::updater {

// 清单来源：只负责「把信封文本取回来」，不碰解码与验签——信任根顺序与来源无关。
// 生产走 HTTP；离线演练／用例注入用固定文本，路径与真机完全一致。
class FeedSource {
   public:
    virtual ~FeedSource() = default;

    virtual std::expected<std::string, UpdateError> fetch() = 0;
};

// HTTP 来源：非 200＝HttpStatus，网络类错误原样透传（不改写成状态码错误）。
// 后两参可选，默认空＝逐字旧行为（调不带请求头的 `get(url)`）。给了静态头或回调时，本源在
// `fetch()` 内自行 `compose_request_headers`（静态头先入、回调追加或同名改写），回调否决＝
// AuthFailed 且请求不发起。**档位语义不在本源内**：Simple 的 HTTPS 前缀门仍由 AutoUpdater 在
// 内置路径上判（源不知道 `SecurityLevel`），注入方自负传输层。
std::shared_ptr<FeedSource> make_http_feed_source(std::shared_ptr<HttpClient> client,
                                                  std::string feed_url,
                                                  std::vector<HttpHeaderEntry> static_headers = {},
                                                  AuthChallenge auth = {});

// 固定文本来源（可多次取用，每次返回同一份拷贝）。
std::shared_ptr<FeedSource> make_static_feed_source(std::string body);

}  // namespace fns::updater
