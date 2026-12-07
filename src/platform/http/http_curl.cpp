#include "fns/kernel/http_transport.h"

// Linux：libcurl 系统实现（#9 WP2 自 updater/src/http_curl.cpp 迁入并扩容）。
// TLS 由 libcurl 的系统后端提供，框架不携带证书栈。
#if !defined(_WIN32) && !defined(__APPLE__)

#include <curl/curl.h>

#include <cstddef>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fns::kernel {
namespace {

struct StreamState {
    const HttpChunkSink* sink = nullptr;
    std::stop_token stop;
    bool cancelled = false;
    // 流式契约开关：非 2xx 时一个块都不交付（见 http_transport.h）。206 属正常交付。
    bool deliver_only_2xx = false;
    long status = 0;
    bool rejected = false;
    // send 路径的响应头采集（重定向自动跟随时只留最终一跳）；stream 侧为 on_head 也采集。
    std::vector<HttpHeaderEntry>* headers = nullptr;
    // 响应头回调：每个「状态行已定且有数据可交付」的响应调用一次，重定向逐跳各一次。
    const HttpHeadSink* on_head = nullptr;
    bool head_fired = false;
    // 响应体上限闸门：超限即停读并置 truncated（返回码借用 cancelled 之外的独立旗）。
    std::size_t max_bytes = 0;
    std::size_t received = 0;
    bool tripped = false;
};

// 头回调统一入口：只在 stream 路径（headers／on_head 齐备）触发，且每跳一次。
void fire_head(StreamState* state) {
    if (state->on_head == nullptr || state->headers == nullptr || state->head_fired) {
        return;
    }
    state->head_fired = true;
    (*state->on_head)(static_cast<int>(state->status), *state->headers);
}

// HEADERFUNCTION：记录状态行（新跳即清空上一跳头）＋采集响应头。
std::size_t on_header(char* data, std::size_t size, std::size_t count, void* user_data) {
    auto* state = static_cast<StreamState*>(user_data);
    const std::size_t bytes = size * count;
    const std::string_view line(data, bytes);
    if (line.rfind("HTTP/", 0) == 0) {
        const std::size_t space = line.find(' ');
        if (space != std::string_view::npos) {
            state->status = std::strtol(line.data() + space + 1, nullptr, 10);
        }
        if (state->headers != nullptr) {
            state->headers->clear();
        }
        state->head_fired = false;  // 新跳＝新响应，头回调需对最终交付体的那一跳再发一次。
        return bytes;               // 状态行与空行不算头。
    }
    if (state->headers == nullptr || line == "\r\n" || line == "\n") {
        return bytes;
    }
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos) {
        return bytes;
    }
    std::string name(line.substr(0, colon));
    std::size_t value_start = colon + 1;
    while (value_start < line.size() && (line[value_start] == ' ' || line[value_start] == '\t')) {
        ++value_start;
    }
    std::string_view value = line.substr(value_start);
    while (!value.empty() && (value.back() == '\r' || value.back() == '\n')) {
        value.remove_suffix(1);
    }
    state->headers->push_back({std::move(name), std::string(value)});
    return bytes;
}

// WRITEFUNCTION 按 libcurl 交付的块回调；返回值等于传入字节数，否则 curl 以错误终止。
std::size_t on_chunk(char* data, std::size_t size, std::size_t count, void* user_data) {
    auto* state = static_cast<StreamState*>(user_data);
    const std::size_t bytes = size * count;
    if (state->stop.stop_requested()) {
        state->cancelled = true;
        return 0;
    }
    fire_head(state);
    if (state->deliver_only_2xx && (state->status < 200 || state->status > 299)) {
        // 流式契约：错误页 body 一个字节都不进 sink；状态码交回调用方映射。
        state->rejected = true;
        return 0;
    }
    if (bytes == 0) {
        return 0;
    }
    std::size_t accepted = bytes;
    if (state->max_bytes != 0 && state->received + bytes > state->max_bytes) {
        accepted = state->max_bytes - state->received;
        state->tripped = true;
    }
    state->received += accepted;
    const std::span<const std::byte> chunk(reinterpret_cast<const std::byte*>(data), accepted);
    if (!(*state->sink)(chunk)) {
        state->cancelled = true;
        return 0;
    }
    if (state->tripped) {
        return 0;  // 借写入错误终止传输，上层按 truncated 当成功收敛。
    }
    return accepted;
}

// RAII 持有 curl_easy 句柄；每次请求前重置选项，避免状态残留。
class CurlTransport final : public HttpTransport {
   public:
    CurlTransport() : handle_(curl_easy_init()) {}

    ~CurlTransport() override {
        if (handle_ != nullptr) {
            curl_easy_cleanup(handle_);
        }
    }

    CurlTransport(const CurlTransport&) = delete;
    CurlTransport& operator=(const CurlTransport&) = delete;

    std::expected<HttpResponse, HttpError> send(const HttpRequest& request) override {
        HttpResponse response;
        const HttpChunkSink accumulator = [&response](std::span<const std::byte> chunk) {
            response.body.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
            return true;
        };
        StreamState state;
        state.sink = &accumulator;
        state.headers = &response.headers;
        state.max_bytes = request.max_response_bytes;
        auto status = perform(request, state);
        if (!status) {
            return std::unexpected(status.error());
        }
        response.status = static_cast<int>(*status);
        response.truncated = state.tripped;
        return response;
    }

    std::expected<int, HttpError> stream(const HttpRequest& request, const HttpChunkSink& sink,
                                         std::stop_token stop,
                                         const HttpHeadSink& on_head) override {
        // 头采集只为 on_head 服务（无回调时不采集，省一次 vector 构造）。
        std::vector<HttpHeaderEntry> headers;
        StreamState state;
        state.sink = &sink;
        state.stop = stop;
        state.deliver_only_2xx = true;
        state.headers = on_head ? &headers : nullptr;
        state.on_head = on_head ? &on_head : nullptr;
        auto status = perform(request, state);
        if (!status) {
            return std::unexpected(status.error());
        }
        // 无体响应（416／204）走不到 WRITEFUNCTION：在此补发，保证「有状态码必有头回调」。
        if (!state.head_fired && state.on_head != nullptr) {
            state.head_fired = true;
            (*state.on_head)(static_cast<int>(*status), headers);
        }
        return static_cast<int>(*status);
    }

   private:
    std::expected<long, HttpError> perform(const HttpRequest& request, StreamState& state) {
        if (handle_ == nullptr) {
            return std::unexpected(HttpError::Network);
        }
        curl_easy_reset(handle_);
        // URL 需以 NUL 结尾，先物化为 std::string。
        const std::string target(request.url);
        curl_easy_setopt(handle_, CURLOPT_URL, target.c_str());
        curl_easy_setopt(handle_, CURLOPT_WRITEFUNCTION, on_chunk);
        curl_easy_setopt(handle_, CURLOPT_WRITEDATA, &state);
        curl_easy_setopt(handle_, CURLOPT_HEADERFUNCTION, on_header);
        curl_easy_setopt(handle_, CURLOPT_WRITEHEADER, &state);
        // 重定向＝请求级开关：0 由命令层逐跳驱动，>0 传输层自动跟随。
        curl_easy_setopt(handle_, CURLOPT_FOLLOWLOCATION, request.max_redirects > 0 ? 1L : 0L);
        if (request.max_redirects > 0) {
            curl_easy_setopt(handle_, CURLOPT_MAXREDIRS, static_cast<long>(request.max_redirects));
        }
        // 连接 15s 固定（与抽取前一致），总时限随请求。
        curl_easy_setopt(handle_, CURLOPT_CONNECTTIMEOUT_MS, 15000L);
        curl_easy_setopt(handle_, CURLOPT_TIMEOUT_MS,
                         request.timeout_ms > 0 ? static_cast<long>(request.timeout_ms) : 30000L);
        // 多线程进程内不安装 SIGINT 处理器时避免 libcurl 使用信号。
        curl_easy_setopt(handle_, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle_, CURLOPT_USERAGENT, request.user_agent.c_str());

        if (request.method != "GET" && request.method != "HEAD") {
            curl_easy_setopt(handle_, CURLOPT_CUSTOMREQUEST, request.method.c_str());
        }
        if (request.method == "HEAD") {
            curl_easy_setopt(handle_, CURLOPT_NOBODY, 1L);
        }
        if (!request.body.empty()) {
            curl_easy_setopt(handle_, CURLOPT_POSTFIELDS, request.body.c_str());
            curl_easy_setopt(handle_, CURLOPT_POSTFIELDSIZE,
                             static_cast<long>(request.body.size()));
        }
        struct SlistGuard {
            curl_slist* head = nullptr;
            ~SlistGuard() {
                if (head != nullptr) {
                    curl_slist_free_all(head);
                }
            }
        } slist;
        std::vector<std::string> lines;
        lines.reserve(request.headers.size());
        for (const auto& header : request.headers) {
            lines.push_back(header.name + ": " + header.value);
        }
        for (const auto& line : lines) {
            slist.head = curl_slist_append(slist.head, line.c_str());
        }
        if (!lines.empty()) {
            curl_easy_setopt(handle_, CURLOPT_HTTPHEADER, slist.head);
        }

        const CURLcode result = curl_easy_perform(handle_);
        if (state.cancelled) {
            return std::unexpected(HttpError::Cancelled);
        }
        if (state.rejected) {
            // 块交付闸门触发于非 200：状态码交回 stream 侧映射。
            return state.status;
        }
        if (result != CURLE_OK && !(state.tripped && result == CURLE_WRITE_ERROR)) {
            return std::unexpected(HttpError::Network);
        }
        long status = 0;
        if (curl_easy_getinfo(handle_, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) {
            return std::unexpected(HttpError::Network);
        }
        return status;
    }

    CURL* handle_;
};

}  // namespace

std::unique_ptr<HttpTransport> make_system_http_transport() {
    return std::make_unique<CurlTransport>();
}

}  // namespace fns::kernel

#endif  // !_WIN32 && !__APPLE__
