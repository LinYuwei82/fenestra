#include "win32_webview.h"

#include <wrl/event.h>

#include <string>
#include <string_view>
#include <utility>

#include "win32_util.h"

namespace fns::kernel::detail {

bool Win32WebView::export_pdf(std::string_view path, PdfExportCallback callback) {
    if (webview_ == nullptr || path.empty()) {
        return false;
    }
    Microsoft::WRL::ComPtr<ICoreWebView2_7> webview7;
    if (FAILED(webview_.As(&webview7)) || webview7 == nullptr) {
        return false;
    }
    auto handler = Microsoft::WRL::Callback<ICoreWebView2PrintToPdfCompletedHandler>(
        [callback = std::move(callback)](HRESULT error_code, BOOL success) -> HRESULT {
            PdfExportResult result;
            result.ok = success != FALSE;
            if (!result.ok) {
                result.error = FAILED(error_code) ? "print_failed" : "write_failed";
            }
            if (callback) {
                callback(result);
            }
            return S_OK;
        });
    const std::wstring target = win32_detail::utf8_to_utf16(path);
    return SUCCEEDED(webview7->PrintToPdf(target.c_str(), nullptr, handler.Get()));
}

}  // namespace fns::kernel::detail
