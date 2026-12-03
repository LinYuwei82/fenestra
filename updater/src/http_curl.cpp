#include "fns/updater/http.h"

// Linux：libcurl 系统实现。TLS 由 libcurl 的系统后端提供，框架不携带证书栈。
#if !defined(_WIN32) && !defined(__APPLE__)

#include <curl/curl.h>

#include <cstddef>
#include <string>
#include <utility>

namespace fns::updater {
namespace {

struct StreamState {
    const HttpChunkSink* sink = nullptr;
    std::stop_token stop;
    bool cancelled = false;
};

// WRITEFUNCTION 按 libcurl 交付的块回调；返回值等于传入字节数，否则 curl 以错误终止。
std::size_t on_chunk(char* data, std::size_t size, std::size_t count, void* user_data) {
    auto* state = static_cast<StreamState*>(user_data);
    const std::size_t bytes = size * count;
    if (state->stop.stop_requested()) {
        state->cancelled = true;
        return 0;
    }
    if (bytes == 0) {
        return 0;
    }
    const std::span<const std::byte> chunk(reinterpret_cast<const std::byte*>(data), bytes);
    if (!(*state->sink)(chunk)) {
        state->cancelled = true;
        return 0;
    }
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
        HttpResponse response;
        auto sink = [&response](std::span<const std::byte> chunk) {
            response.body.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
            return true;
        };
        auto status = perform(url, sink, std::stop_token{});
        if (!status) {
            return std::unexpected(status.error());
        }
        response.status = *status;
        return response;
    }

    std::expected<void, UpdateError> get_stream(std::string_view url, const HttpChunkSink& sink,
                                                std::stop_token stop) override {
        auto status = perform(url, sink, stop);
        if (!status) {
            return std::unexpected(status.error());
        }
        if (*status != 200) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        return {};
    }

   private:
    std::expected<long, UpdateError> perform(std::string_view url, const HttpChunkSink& sink,
                                             std::stop_token stop) {
        if (handle_ == nullptr) {
            return std::unexpected(UpdateError::Network);
        }
        curl_easy_reset(handle_);
        StreamState state{&sink, stop};
        // URL 需以 NUL 结尾，先物化为 std::string。
        const std::string target(url);
        curl_easy_setopt(handle_, CURLOPT_URL, target.c_str());
        curl_easy_setopt(handle_, CURLOPT_WRITEFUNCTION, on_chunk);
        curl_easy_setopt(handle_, CURLOPT_WRITEDATA, &state);
        // 对齐 WinHTTP 行为：默认跟随重定向，上限 20 跳。
        curl_easy_setopt(handle_, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle_, CURLOPT_MAXREDIRS, 20L);
        // 连接 15s / 整体 30s，与 WinHTTP 的超时配置一致。
        curl_easy_setopt(handle_, CURLOPT_CONNECTTIMEOUT_MS, 15000L);
        curl_easy_setopt(handle_, CURLOPT_TIMEOUT_MS, 30000L);
        // 多线程进程内不安装 SIGINT 处理器时避免 libcurl 使用信号。
        curl_easy_setopt(handle_, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle_, CURLOPT_USERAGENT, "fenestra-updater/1.0");

        const CURLcode result = curl_easy_perform(handle_);
        if (state.cancelled) {
            return std::unexpected(UpdateError::Cancelled);
        }
        if (result != CURLE_OK) {
            return std::unexpected(UpdateError::Network);
        }
        long status = 0;
        if (curl_easy_getinfo(handle_, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) {
            return std::unexpected(UpdateError::Network);
        }
        return status;
    }

    CURL* handle_;
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() { return std::make_unique<CurlClient>(); }

}  // namespace fns::updater

#endif  // !_WIN32 && !__APPLE__
