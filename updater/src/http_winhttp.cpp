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

#include <cstddef>
#include <string>
#include <utility>

namespace fns::updater {
namespace {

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
                                           WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session) {
            return std::unexpected(UpdateError::Network);
        }
        // 解析/连接/发送/接收超时，避免手动检查时无限阻塞。
        WinHttpSetTimeouts(session.get(), 15000, 15000, 15000, 30000);

        const std::wstring host(components.lpszHostName, components.dwHostNameLength);
        InternetHandle connection(
            WinHttpConnect(session.get(), host.c_str(), components.nPort, 0));
        if (!connection) {
            return std::unexpected(UpdateError::Network);
        }

        std::wstring target(components.lpszUrlPath, components.dwUrlPathLength);
        if (components.lpszExtraInfo != nullptr) {
            target.append(components.lpszExtraInfo, components.dwExtraInfoLength);
        }

        const DWORD flags =
            (components.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        InternetHandle request(WinHttpOpenRequest(connection.get(), L"GET", target.c_str(),
                                                  nullptr, WINHTTP_NO_REFERER,
                                                  WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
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

        DWORD status = 0;
        DWORD status_size = sizeof(status);
        if (!WinHttpQueryHeaders(request.get(),
                                 WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                 WINHTTP_NO_HEADER_INDEX)) {
            return std::unexpected(UpdateError::Network);
        }

        HttpResponse response;
        response.status = static_cast<int>(status);

        while (true) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.get(), &available)) {
                return std::unexpected(UpdateError::Network);
            }
            if (available == 0) {
                break;
            }

            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request.get(), chunk.data(), available, &read)) {
                return std::unexpected(UpdateError::Network);
            }
            if (read == 0) {
                break;
            }
            response.body.append(chunk.data(), read);
        }
        return response;
    }
};

}  // namespace

std::unique_ptr<HttpClient> make_system_http_client() {
    return std::make_unique<WinHttpClient>();
}

}  // namespace fns::updater

#endif  // _WIN32
