#include "fns/kernel/http_transport.h"

// Windows：WinHTTP 系统实现（#9 WP2 自 updater/src/http_winhttp.cpp 迁入并扩容）。
#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <winhttp.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace fns::kernel {
namespace {

// 与 WinHTTP 默认内部缓冲对齐的读取块；不额外调优。
constexpr DWORD kReadBufferSize = 64 * 1024;

// RAII 包装 WinHTTP 句柄，异常安全的关闭顺序保证。
class InternetHandle {
   public:
    explicit InternetHandle(HINTERNET handle = nullptr) noexcept : handle_(handle) {}

    ~InternetHandle() {
        if (handle_ != nullptr) {
            WinHttpCloseHandle(handle_);
        }
    }

    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;

    InternetHandle(InternetHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    InternetHandle& operator=(InternetHandle&& other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                WinHttpCloseHandle(handle_);
            }
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HINTERNET get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }

   private:
    HINTERNET handle_;
};

// 进程级共享 WinHTTP 会话（e2e_cmd_plane_leak 根修，真机二分判例）：winhttp.dll 对
// 「新建会话＋发出真实请求」每会话每请求永久滞留 ~1 个内核 Event（12s 沉降不回落；
// 单会话复用 60 请求 k=0.00，仅首轮一次性初始化）。会话开闭因此收敛为整进程一次，
// UA/超时/重定向策略下沉到请求句柄（Win8+ 支持，仓基线 Win10/11）。connection 与
// request 仍每请求新建；会话句柄并发创建子句柄按 MSDN 线程安全，懒建自守互斥。
constexpr wchar_t kSessionUserAgent[] = L"fenestra-http/1.0";

class SharedSession {
   public:
    HINTERNET get() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!handle_) {
            handle_ =
                InternetHandle(WinHttpOpen(kSessionUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        }
        return handle_.get();
    }

   private:
    std::mutex mutex_;
    InternetHandle handle_;
};

SharedSession& shared_session() {
    static SharedSession session;
    return session;
}

std::expected<std::wstring, HttpError> to_wide(std::string_view text) {
    if (text.empty()) {
        return std::wstring{};
    }
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return std::unexpected(HttpError::Network);
    }
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), out.data(), length) <= 0) {
        return std::unexpected(HttpError::Network);
    }
    return out;
}

std::string wide_to_utf8(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length,
                        nullptr, nullptr);
    return out;
}

// 全响应头采集：WINHTTP_QUERY_RAW_HEADERS_CRLF 以 \r\n 分隔，逐行拆 name: value。
void collect_headers(HINTERNET request, std::vector<HttpHeaderEntry>& out) {
    DWORD size = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                        nullptr, &size, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size <= 2) {
        return;
    }
    std::wstring buffer(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                             buffer.data(), &size, WINHTTP_NO_HEADER_INDEX)) {
        return;
    }
    std::wstring_view lines(buffer.data(), size / sizeof(wchar_t));
    while (!lines.empty()) {
        const std::size_t end = lines.find(L'\r');
        const std::wstring_view line =
            end == std::wstring_view::npos ? lines : lines.substr(0, end);
        const std::size_t colon = line.find(L':');
        if (colon != std::wstring_view::npos) {
            out.push_back(
                {wide_to_utf8(line.substr(0, colon)), wide_to_utf8(line.substr(colon + 1))});
        }
        if (end == std::wstring_view::npos) {
            break;
        }
        lines = lines.substr(end + 2 <= lines.size() ? end + 2 : lines.size());
    }
}

class WinHttpTransport final : public HttpTransport {
   public:
    std::expected<HttpResponse, HttpError> send(const HttpRequest& request) override {
        HttpResponse response;
        auto sink = [&response](std::span<const std::byte> chunk) {
            response.body.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
            return true;
        };
        int status = 0;
        bool truncated = false;
        auto performed =
            perform(request, sink, std::stop_token{}, status, truncated, &response.headers, false);
        if (!performed) {
            return std::unexpected(performed.error());
        }
        response.status = status;
        response.truncated = truncated;
        return response;
    }

    std::expected<int, HttpError> stream(const HttpRequest& request, const HttpChunkSink& sink,
                                         std::stop_token stop,
                                         const HttpHeadSink& on_head) override {
        int status = 0;
        bool truncated = false;
        // 流式路径非 2xx 零交付（契约见 http_transport.h），status 原样回给调用方映射。
        // 需要 on_head 时同步采集响应头，二者共用同一次查询结果。
        std::vector<HttpHeaderEntry> headers;
        auto performed = perform(request, sink, stop, status, truncated,
                                 on_head ? &headers : nullptr, true, on_head ? &on_head : nullptr);
        if (!performed) {
            return std::unexpected(performed.error());
        }
        return status;
    }

   private:
    std::expected<void, HttpError> perform(const HttpRequest& request, const HttpChunkSink& sink,
                                           std::stop_token stop, int& status, bool& truncated,
                                           std::vector<HttpHeaderEntry>* headers,
                                           bool deliver_only_2xx,
                                           const HttpHeadSink* on_head = nullptr) {
        auto wide_url = to_wide(request.url);
        if (!wide_url) {
            return std::unexpected(wide_url.error());
        }
        auto wide_ua = to_wide(request.user_agent);
        if (!wide_ua) {
            return std::unexpected(wide_ua.error());
        }
        auto wide_method = to_wide(request.method.empty() ? std::string_view("GET")
                                                          : std::string_view(request.method));
        if (!wide_method) {
            return std::unexpected(wide_method.error());
        }

        URL_COMPONENTS components{};
        components.dwStructSize = sizeof(components);
        // 长度为 -1 表示让 WinHTTP 把指针指向输入 URL 内部。
        components.dwSchemeLength = static_cast<DWORD>(-1);
        components.dwHostNameLength = static_cast<DWORD>(-1);
        components.dwUrlPathLength = static_cast<DWORD>(-1);
        components.dwExtraInfoLength = static_cast<DWORD>(-1);

        if (!WinHttpCrackUrl(wide_url->c_str(), 0, 0, &components)) {
            return std::unexpected(HttpError::Network);
        }

        const HINTERNET session = shared_session().get();
        if (session == nullptr) {
            return std::unexpected(HttpError::Network);
        }

        const std::wstring host(components.lpszHostName, components.dwHostNameLength);
        InternetHandle connection(WinHttpConnect(session, host.c_str(), components.nPort, 0));
        if (!connection) {
            return std::unexpected(HttpError::Network);
        }

        std::wstring target(components.lpszUrlPath, components.dwUrlPathLength);
        if (components.lpszExtraInfo != nullptr) {
            target.append(components.lpszExtraInfo, components.dwExtraInfoLength);
        }

        const DWORD flags = (components.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        InternetHandle request_handle(
            WinHttpOpenRequest(connection.get(), wide_method->c_str(), target.c_str(), nullptr,
                               WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
        if (!request_handle) {
            return std::unexpected(HttpError::Network);
        }
        // 会话级三选项下沉到请求句柄（会话现为进程共享，不可再按请求改会话属性）：
        // 重定向＝0 交命令层逐跳；>0 自动跟随（WinHTTP 内部上限 10 跳）。
        DWORD redirect_policy = request.max_redirects > 0 ? WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS
                                                          : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!WinHttpSetOption(request_handle.get(), WINHTTP_OPTION_REDIRECT_POLICY,
                              &redirect_policy, sizeof(redirect_policy))) {
            return std::unexpected(HttpError::Network);
        }
        // UA 非空时逐请求覆盖（空＝沿用会话默认）。MSDN：长度以字符计且须含 NULL 终止符。
        if (!wide_ua->empty() &&
            !WinHttpSetOption(request_handle.get(), WINHTTP_OPTION_USER_AGENT, wide_ua->data(),
                              static_cast<DWORD>(wide_ua->size() + 1))) {
            return std::unexpected(HttpError::Network);
        }
        // 解析/连接/发送/接收超时，避免手动检查时无限阻塞；总时限随请求。
        const DWORD receive_timeout =
            request.timeout_ms > 0 ? static_cast<DWORD>(request.timeout_ms) : 30000;
        WinHttpSetTimeouts(request_handle.get(), 15000, 15000, 15000, receive_timeout);

        // 请求头：逐条 "Name: Value" 追加；空值仅发 name。
        for (const auto& header : request.headers) {
            auto wide_header = to_wide(header.name + ": " + header.value);
            if (!wide_header) {
                return std::unexpected(wide_header.error());
            }
            if (!WinHttpAddRequestHeaders(request_handle.get(), wide_header->c_str(),
                                          static_cast<DWORD>(-1),
                                          WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
                return std::unexpected(HttpError::Network);
            }
        }

        const DWORD body_length = static_cast<DWORD>(request.body.size());
        if (!WinHttpSendRequest(request_handle.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                request.body.empty() ? WINHTTP_NO_REQUEST_DATA
                                                     : const_cast<char*>(request.body.data()),
                                body_length, body_length, 0)) {
            return std::unexpected(HttpError::Network);
        }
        if (!WinHttpReceiveResponse(request_handle.get(), nullptr)) {
            return std::unexpected(HttpError::Network);
        }

        DWORD code = 0;
        DWORD code_size = sizeof(code);
        if (!WinHttpQueryHeaders(
                request_handle.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &code, &code_size, WINHTTP_NO_HEADER_INDEX)) {
            return std::unexpected(HttpError::Network);
        }
        status = static_cast<int>(code);
        if (headers != nullptr) {
            collect_headers(request_handle.get(), *headers);
        }
        // 头回调先于交付闸门：非 2xx（416／404）同样要让调用方看到状态与响应头。
        // 重定向自动跟随时 WinHttpReceiveResponse 只给出最终响应，故本处一次即够。
        if (on_head != nullptr && headers != nullptr) {
            (*on_head)(status, *headers);
        }
        if (deliver_only_2xx && (status < 200 || status > 299)) {
            // 流式契约：错误页 body 一个字节都不进 sink。
            return {};
        }

        std::array<char, kReadBufferSize> buffer{};
        std::size_t received = 0;
        while (true) {
            if (stop.stop_requested()) {
                return std::unexpected(HttpError::Cancelled);
            }
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request_handle.get(), &available)) {
                return std::unexpected(HttpError::Network);
            }
            if (available == 0) {
                break;
            }

            const DWORD to_read = std::min<DWORD>(available, kReadBufferSize);
            DWORD read = 0;
            if (!WinHttpReadData(request_handle.get(), buffer.data(), to_read, &read)) {
                return std::unexpected(HttpError::Network);
            }
            if (read == 0) {
                break;
            }
            std::size_t accepted = read;
            if (request.max_response_bytes != 0 &&
                received + accepted > request.max_response_bytes) {
                accepted = request.max_response_bytes - received;
                truncated = true;
            }
            received += accepted;
            const std::span<const std::byte> chunk(
                reinterpret_cast<const std::byte*>(buffer.data()), accepted);
            if (!sink(chunk)) {
                return std::unexpected(HttpError::Cancelled);
            }
            if (truncated) {
                break;  // 上限即停读；连接由句柄析构回收。
            }
        }
        return {};
    }
};

}  // namespace

std::unique_ptr<HttpTransport> make_system_http_transport() {
    return std::make_unique<WinHttpTransport>();
}

}  // namespace fns::kernel

#endif  // _WIN32
