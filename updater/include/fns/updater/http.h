#pragma once

#include <expected>
#include <memory>
#include <string>
#include <string_view>

#include "fns/updater/error.h"

namespace fns::updater {

struct HttpResponse {
    int status = 0;
    std::string body;
};

// 网络抽象；测试用 Fake 实现，生产走系统 API。
class HttpClient {
public:
    virtual ~HttpClient() = default;
    virtual std::expected<HttpResponse, UpdateError> get(std::string_view url) = 0;
};

// Windows 返回 WinHTTP 实现；其他平台返回始终报 UnsupportedPlatform 的实现。
std::unique_ptr<HttpClient> make_system_http_client();

}  // namespace fns::updater
