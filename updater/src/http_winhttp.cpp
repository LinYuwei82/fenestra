#include "fns/updater/http.h"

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
#include <string>
#include <utility>

namespace fns::updater {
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

std::expected<std::wstring, UpdateError> to_wide(std::string_view text) {
    if (text.empty()) {
        return std::wstring{};
    }
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return std::unexpected(UpdateError::Network);
    }
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), out.data(), length) <= 0) {
        return std::unexpected(UpdateError::Network);
    }
    return out;
}

class WinHttpClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        HttpResponse response;
        auto sink = [&response](std::span<const std::byte> chunk) {
            response.body.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
            return true;
        };
        int status = 0;
        auto performed = perform(url, sink, std::stop_token{}, status);
        if (!performed) {
            return std::unexpected(performed.error());
        }
        response.status = status;
        return response;
    }

    std::expected<void, UpdateError> get_stream(std::string_view url, const HttpChunkSink& sink,
                                                std::stop_token stop) override {
        int status = 0;
        // 流式路径非 200 零交付（契约见 http.h），status 交由 get_stream 映射。
        auto performed = perform(url, sink, stop, status, true);
        if (!performed) {
            return std::unexpected(performed.error());
        }
        if (status != 200) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        return {};
    }

   private:
    std::expected<void, UpdateError> perform(std::string_view url, const HttpChunkSink& sink,
                                             std::stop_token stop, int& status,
                                             bool zero_deliver_on_non_200 = false) {
        auto wide_url = to_wide(url);
        if (!wide_url) {
            return std::unexpected(wide_url.error());
        }

        URL_COMPONENTS components{};
        components.dwStructSize = sizeof(components);
        // 长度为 -1 表示让 WinHTTP 把指针指向输入 URL 内部。
        components.dwSchemeLength = static_cast<DWORD>(-1);
        components.dwHostNameLength = static_cast<DWORD>(-1);
        components.dwUrlPathLength = static_cast<DWORD>(-1);
        components.dwExtraInfoLength = static_cast<DWORD>(-1);

        if (!WinHttpCrackUrl(wide_url->c_str(), 0, 0, &components)) {
            return std::unexpected(UpdateError::Network);
        }

        InternetHandle session(WinHttpOpen(L"fenestra-updater/1.0",
                                           WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                           WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session) {
            return std::unexpected(UpdateError::Network);
        }
        // 解析/连接/发送/接收超时，避免手动检查时无限阻塞。
        WinHttpSetTimeouts(session.get(), 15000, 15000, 15000, 30000);

        const std::wstring host(components.lpszHostName, components.dwHostNameLength);
        InternetHandle connection(WinHttpConnect(session.get(), host.c_str(), components.nPort, 0));
        if (!connection) {
            return std::unexpected(UpdateError::Network);
        }

        std::wstring target(components.lpszUrlPath, components.dwUrlPathLength);
        if (components.lpszExtraInfo != nullptr) {
            target.append(components.lpszExtraInfo, components.dwExtraInfoLength);
        }

        const DWORD flags = (components.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        InternetHandle request(WinHttpOpenRequest(connection.get(), L"GET", target.c_str(), nullptr,
                                                  WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                  flags));
        if (!request) {
            return std::unexpected(UpdateError::Network);
        }

        if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
            return std::unexpected(UpdateError::Network);
        }
        if (!WinHttpReceiveResponse(request.get(), nullptr)) {
            return std::unexpected(UpdateError::Network);
        }

        DWORD code = 0;
        DWORD code_size = sizeof(code);
        if (!WinHttpQueryHeaders(
                request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &code, &code_size, WINHTTP_NO_HEADER_INDEX)) {
            return std::unexpected(UpdateError::Network);
        }
        status = static_cast<int>(code);
        if (zero_deliver_on_non_200 && status != 200) {
            // 流式契约：错误页 body 一个字节都不进 sink。
            return {};
        }

        std::array<char, kReadBufferSize> buffer{};
        while (true) {
            if (stop.stop_requested()) {
                return std::unexpected(UpdateError::Cancelled);
            }
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.get(), &available)) {
                return std::unexpected(UpdateError::Network);
            }
            if (available == 0) {
                break;
            }

            const DWORD to_read = std::min<DWORD>(available, kReadBufferSize);
            DWORD read = 0;
            if (!WinHttpReadData(request.get(), buffer.data(), to_read, &read)) {
                return std::unexpected(UpdateError::Network);
            }
            if (read == 0) {
                break;
            }
            const std::span<const std::byte> chunk(
                reinterpret_cast<const std::byte*>(buffer.data()), read);
            if (!sink(chunk)) {
                return std::unexpected(UpdateError::Cancelled);
            }
        }
        return {};
    }
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() { return std::make_unique<WinHttpClient>(); }

}  // namespace fns::updater

#endif  // _WIN32
