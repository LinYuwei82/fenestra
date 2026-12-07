// 请求头组装与地址方案判定：清单取数与包体取数共用同一真源，避免「清单带了鉴权头、
// 下载没带」这类只在私有源上暴露的分裂行为。
#include <cctype>
#include <vector>

#include "fns/updater/http.h"

namespace fns::updater {

bool url_is_https(std::string_view url) noexcept {
    constexpr std::string_view prefix = "https://";
    if (url.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const int got = std::toupper(static_cast<int>(static_cast<unsigned char>(url[i])));
        const int want = std::toupper(static_cast<int>(static_cast<unsigned char>(prefix[i])));
        if (got != want) {
            return false;
        }
    }
    return true;
}

bool compose_request_headers(std::string_view url, const std::vector<HttpHeaderEntry>& static_headers,
                             const AuthChallenge& auth, std::vector<HttpHeaderEntry>& out) {
    out = static_headers;
    if (!auth) {
        return true;
    }
    if (!auth(url, out)) {
        return false;
    }
    // 回调可以整表重写（例如按 host 收窄凭据），这里只保证不出现空名头：空名到平台层
    // 会被丢弃或造成畸形请求头，宁可在组装处判掉。
    std::erase_if(out, [](const HttpHeaderEntry& entry) { return entry.name.empty(); });
    return true;
}

}  // namespace fns::updater
