#include "webview2_asset.h"

#include <objbase.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>

#include <string>
#include <string_view>

#include "fns/kernel/asset.h"

namespace fns::kernel::win32_detail {
namespace {

std::string utf16_to_utf8(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), size,
                        nullptr, nullptr);
    return utf8;
}

std::wstring utf8_to_utf16(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

// 把内存正文包装成 WebResourceResponse；构造失败时不回包，由引擎按默认错误处理。
void attach_response(ICoreWebView2WebResourceRequestedEventArgs* args,
                     ICoreWebView2Environment* environment, int status, const wchar_t* reason,
                     const std::wstring& headers, std::string_view body) {
    Microsoft::WRL::ComPtr<IStream> stream;
    if (!body.empty()) {
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.GetAddressOf()))) {
            return;
        }
        ULONG written = 0;
        if (FAILED(stream->Write(body.data(), static_cast<ULONG>(body.size()), &written))) {
            return;
        }
        LARGE_INTEGER origin{};
        origin.QuadPart = 0;
        (void)stream->Seek(origin, STREAM_SEEK_SET, nullptr);
    }

    Microsoft::WRL::ComPtr<ICoreWebView2WebResourceResponse> response;
    if (FAILED(environment->CreateWebResourceResponse(stream.Get(), status, reason, headers.c_str(),
                                                      response.GetAddressOf()))) {
        return;
    }
    (void)args->put_Response(response.Get());
}

void handle_request(const AssetProvider& provider, ICoreWebView2Environment* environment,
                    ICoreWebView2WebResourceRequestedEventArgs* args,
                    const DocumentFallbackCallback& on_document_404, const DiagnosticSink& diag) {
    Microsoft::WRL::ComPtr<ICoreWebView2WebResourceRequest> request;
    LPWSTR raw_uri = nullptr;
    if (FAILED(args->get_Request(request.GetAddressOf())) || request == nullptr ||
        FAILED(request->get_Uri(&raw_uri)) || raw_uri == nullptr) {
        return;
    }
    const std::string uri = utf16_to_utf8(raw_uri);
    CoTaskMemFree(raw_uri);

    const auto path = asset_path_from_url(uri);
    if (!path) {
        attach_response(args, environment, 404, L"Not Found", L"Content-Type: text/plain\r\n",
                        "invalid app:// url");
        return;
    }

    bool used_404 = false;
    const auto content = load_asset_or_404(provider, *path, used_404, diag);
    if (!content) {
        attach_response(args, environment, 404, L"Not Found", L"Content-Type: text/plain\r\n",
                        "asset not found");
        return;
    }

    // 主文档走 404 回退时记录 URI：HTTP 404 会让 NavigationCompleted 报失败。
    if (used_404 && on_document_404) {
        COREWEBVIEW2_WEB_RESOURCE_CONTEXT context = COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL;
        (void)args->get_ResourceContext(&context);
        if (context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT) {
            on_document_404(uri);
        }
    }

    std::wstring headers = L"Content-Type: ";
    headers += utf8_to_utf16(used_404 ? std::string_view("text/html") : mime_type_for(*path));
    headers += L"\r\nCache-Control: no-cache";
    attach_response(args, environment, used_404 ? 404 : 200, used_404 ? L"Not Found" : L"OK",
                    headers, *content);
}

}  // namespace

bool attach_asset_interceptor(ICoreWebView2* webview, ICoreWebView2Environment* environment,
                              const AssetProvider& provider, EventRegistrationToken& token,
                              DocumentFallbackCallback on_document_404, DiagnosticSink diag) {
    if (webview == nullptr || environment == nullptr) {
        return false;
    }
    if (FAILED(webview->AddWebResourceRequestedFilter(L"app://*",
                                                      COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL))) {
        return false;
    }
    // 处理器内部持有环境引用：即使 WebView 侧的成员先释放，回调也不会悬空。
    Microsoft::WRL::ComPtr<ICoreWebView2Environment> environment_ref = environment;
    return SUCCEEDED(webview->add_WebResourceRequested(
        Microsoft::WRL::Callback<ICoreWebView2WebResourceRequestedEventHandler>(
            [&provider, environment_ref, on_document_404, diag](
                ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                if (args != nullptr) {
                    handle_request(provider, environment_ref.Get(), args, on_document_404, diag);
                }
                return S_OK;
            })
            .Get(),
        &token));
}

}  // namespace fns::kernel::win32_detail
