#include "fns/updater/http.h"

// Linux：libcurl 系统实现。TLS 由 libcurl 的系统后端提供，框架不携带证书栈。
#if !defined(_WIN32) && !defined(__APPLE__)

#include <curl/curl.h>

#include <cstddef>
#include <string>
#include <utility>

namespace fns::updater {
namespace {

// WRITEFUNCTION 收集响应体；返回值必须等于传入字节数，否则 curl 以错误终止。
std::size_t on_body(char* data, std::size_t size, std::size_t count, void* user_data) {
    auto* body = static_cast<std::string*>(user_data);
    const std::size_t bytes = size * count;
    body->append(data, bytes);
    return bytes;
}

// RAII 持有 curl_easy 句柄；每次 GET 前重置选项，避免状态残留。
class CurlClient final : public HttpClient {
public:
    CurlClient() : handle_(curl_easy_init()) {}

    ~CurlClient() override {
        if (handle_ != nullptr) {
            curl_easy_cleanup(handle_);
        }
    }

    CurlClient(const CurlClient&) = delete;
    CurlClient& operator=(const CurlClient&) = delete;

    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        if (handle_ == nullptr) {
            return std::unexpected(UpdateError::Network);
        }
        curl_easy_reset(handle_);
        HttpResponse response;
        // URL 需以 NUL 结尾，先物化为 std::string。
        const std::string target(url);
        curl_easy_setopt(handle_, CURLOPT_URL, target.c_str());
        curl_easy_setopt(handle_, CURLOPT_WRITEFUNCTION, on_body);
        curl_easy_setopt(handle_, CURLOPT_WRITEDATA, &response.body);
        // 对齐 WinHTTP 行为：默认跟随重定向，上限 20 跳。
        curl_easy_setopt(handle_, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle_, CURLOPT_MAXREDIRS, 20L);
        // 连接 15s / 整体 30s，与 WinHTTP 的超时配置一致。
        curl_easy_setopt(handle_, CURLOPT_CONNECTTIMEOUT_MS, 15000L);
        curl_easy_setopt(handle_, CURLOPT_TIMEOUT_MS, 30000L);
        // 多线程进程内不安装 SIGINT 处理器时避免 libcurl 使用信号。
        curl_easy_setopt(handle_, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle_, CURLOPT_USERAGENT, "fenestra-updater/1.0");

        if (const CURLcode result = curl_easy_perform(handle_); result != CURLE_OK) {
            return std::unexpected(UpdateError::Network);
        }
        long status = 0;
        if (curl_easy_getinfo(handle_, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) {
            return std::unexpected(UpdateError::Network);
        }
        response.status = static_cast<int>(status);
        return response;
    }

private:
    CURL* handle_;
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() {
    return std::make_unique<CurlClient>();
}

}  // namespace fns::updater

#endif  // !_WIN32 && !__APPLE__
