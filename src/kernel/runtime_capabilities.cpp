#include "fns/kernel/runtime.h"

#include <optional>
#include <string_view>
#include <utility>

namespace fns::kernel {

bool Runtime::notify(const Notification& notification) {
    if (!platform_ || !valid_notification(notification)) {
        return false;
    }
    return platform_->notify(notification);
}

bool Runtime::set_clipboard_text(std::string_view text) {
    return platform_ ? platform_->clipboard_set_text(text) : false;
}

std::optional<std::string> Runtime::clipboard_text() const {
    return platform_ ? platform_->clipboard_get_text() : std::nullopt;
}

bool Runtime::set_clipboard_html(std::string_view html, std::string_view plain_text) {
    return platform_ ? platform_->clipboard_set_html(html, plain_text) : false;
}

std::optional<std::string> Runtime::clipboard_html() const {
    return platform_ ? platform_->clipboard_get_html() : std::nullopt;
}

bool Runtime::set_clipboard_image_png(std::string_view png_bytes) {
    if (png_bytes.empty()) {
        return false;
    }
    return platform_ ? platform_->clipboard_set_image_png(png_bytes) : false;
}

std::optional<std::string> Runtime::clipboard_image_png() const {
    return platform_ ? platform_->clipboard_get_image_png() : std::nullopt;
}

bool Runtime::eval_script(std::string_view script, EvalCallback callback, std::size_t index) {
    WebView* view = webview_at(index);
    return view != nullptr && view->eval_with_result(script, std::move(callback));
}

bool Runtime::export_pdf(std::string_view path, PdfExportCallback callback, std::size_t index) {
    WebView* view = webview_at(index);
    return view != nullptr && view->export_pdf(path, std::move(callback));
}

Status Runtime::set_file_drop_handler(FileDropCallback callback, std::size_t index) {
    WebView* view = webview_at(index);
    return view != nullptr ? view->set_file_drop_handler(std::move(callback))
                           : Status::InvalidArgument;
}

Status Runtime::perform_standard_edit(StandardEditCommand command, std::size_t index) {
    WebView* view = webview_at(index);
    return view != nullptr ? view->perform_standard_edit(command) : Status::InvalidArgument;
}

bool Runtime::set_secret(const Secret& secret) {
    if (!platform_ || validate_secret(secret) != Status::Ok) {
        return false;
    }
    return platform_->secret_write(secret);
}

std::optional<std::string> Runtime::secret(std::string_view service,
                                           std::string_view account) const {
    return platform_ ? platform_->secret_read(service, account) : std::nullopt;
}

bool Runtime::delete_secret(std::string_view service, std::string_view account) {
    return platform_ ? platform_->secret_delete(service, account) : false;
}

}  // namespace fns::kernel
