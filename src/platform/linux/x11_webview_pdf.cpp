#include "x11_webview.h"

#include <string>
#include <string_view>
#include <utility>

namespace fns::kernel::detail {

bool GtkWebView::export_pdf(std::string_view path, PdfExportCallback callback) {
    if (web_ == nullptr || path.empty()) {
        return false;
    }
    WebKitPrintOperation* operation = webkit_print_operation_new(WEBKIT_WEB_VIEW(web_));
    if (operation == nullptr) {
        return false;
    }
    const std::string target(path);
    webkit_print_operation_set_export_filename(operation, target.c_str());
    auto* holder = new PdfExportCallback(std::move(callback));
    g_signal_connect(operation, "finished", G_CALLBACK(on_pdf_finished), holder);
    g_signal_connect(operation, "failed", G_CALLBACK(on_pdf_failed), holder);
    webkit_print_operation_print(operation);
    g_object_unref(operation);
    return true;
}

void GtkWebView::on_pdf_finished(WebKitPrintOperation* operation, gpointer user_data) {
    (void)operation;
    auto* callback = static_cast<PdfExportCallback*>(user_data);
    if (callback != nullptr) {
        PdfExportResult result;
        result.ok = true;
        if (*callback) {
            (*callback)(result);
        }
        delete callback;
    }
}

void GtkWebView::on_pdf_failed(WebKitPrintOperation* operation, GError* error, gpointer user_data) {
    (void)operation;
    auto* callback = static_cast<PdfExportCallback*>(user_data);
    if (callback != nullptr) {
        PdfExportResult result;
        result.ok = false;
        result.error =
            error != nullptr && error->message != nullptr ? error->message : "print_failed";
        if (*callback) {
            (*callback)(result);
        }
        delete callback;
    }
}

}  // namespace fns::kernel::detail
