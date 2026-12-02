#include "x11_webview.h"

#include <string>
#include <utility>
#include <vector>

namespace fns::kernel::detail {

Status GtkWebView::set_file_drop_handler(FileDropCallback callback) {
    if (web_ == nullptr) {
        return Status::Failed;
    }
    drop_cb_ = std::move(callback);
    return Status::Ok;
}

void GtkWebView::on_drag_data_received(GtkWidget* widget, GdkDragContext* context, gint x, gint y,
                                       GtkSelectionData* data, guint info, guint time,
                                       gpointer user_data) {
    (void)widget;
    (void)context;
    (void)x;
    (void)y;
    (void)info;
    (void)time;
    auto* self = static_cast<GtkWebView*>(user_data);
    if (self == nullptr || !self->drop_cb_ || data == nullptr) {
        return;
    }
    gchar** uris = gtk_selection_data_get_uris(data);
    if (uris == nullptr) {
        return;
    }
    std::vector<std::string> paths;
    for (gchar** cursor = uris; *cursor != nullptr; ++cursor) {
        gchar* filename = g_filename_from_uri(*cursor, nullptr, nullptr);
        if (filename != nullptr) {
            paths.emplace_back(filename);
            g_free(filename);
        }
    }
    g_strfreev(uris);
    if (!paths.empty()) {
        self->drop_cb_(std::move(paths));
    }
}

}  // namespace fns::kernel::detail
