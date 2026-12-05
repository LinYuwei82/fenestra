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

bool Win32WebView::print() {
    if (webview_ == nullptr) {
        return false;
    }
    Microsoft::WRL::ComPtr<ICoreWebView2_16> webview16;
    if (FAILED(webview_.As(&webview16)) || webview16 == nullptr) {
        // 运行时低于 1.0.1901.177 时没有 ShowPrintUI：保持旧行为。
        return WebViewAccessibilityBase::print();
    }
    return SUCCEEDED(webview16->ShowPrintUI(COREWEBVIEW2_PRINT_DIALOG_KIND_BROWSER));
}

}  // namespace fns::kernel::detail
