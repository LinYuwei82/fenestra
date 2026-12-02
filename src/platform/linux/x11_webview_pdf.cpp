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
    // WebKitGTK 没有导出文件名 API：通过 GTK 打印设置指定 PDF 输出 URI。
    GtkPrintSettings* settings = gtk_print_settings_new();
    gtk_print_settings_set(settings, GTK_PRINT_SETTINGS_OUTPUT_FILE_FORMAT, "pdf");
    gchar* uri = g_filename_to_uri(target.c_str(), nullptr, nullptr);
    if (uri == nullptr) {
        gtk_print_settings_unref(settings);
        g_object_unref(operation);
        return false;
    }
    gtk_print_settings_set(settings, GTK_PRINT_SETTINGS_OUTPUT_URI, uri);
    g_free(uri);
    webkit_print_operation_set_print_settings(operation, settings);
    gtk_print_settings_unref(settings);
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
