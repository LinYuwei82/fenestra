// GTK 文件对话框实现：GtkFileChooserNative 非阻塞弹出，response 信号回传结果。
#include "x11_system_gtk.h"

#include <gtk/gtk.h>

#include <string>
#include <utility>

namespace fns::kernel::gtk_detail {
namespace {

// 跨 C 回调边界的上下文：持有对话框引用与用户回调，响应后整体释放。
struct DialogContext {
    GtkFileChooserNative* native = nullptr;
    FileDialogCallback callback;
};

// 收集当前选择；路径无法本地化（如远端 URI）时跳过该项。
void collect_paths(GtkFileChooserNative* native, FileDialogResult& result) {
    GListModel* files = gtk_file_chooser_get_files(GTK_FILE_CHOOSER(native));
    if (files == nullptr) {
        return;
    }
    const guint count = g_list_model_get_n_items(files);
    for (guint i = 0; i < count; ++i) {
        GFile* file = G_FILE(g_list_model_get_item(files, i));
        if (file == nullptr) {
            continue;
        }
        gchar* path = g_file_get_path(file);
        if (path != nullptr) {
            result.paths.emplace_back(path);
            g_free(path);
        }
        g_object_unref(file);
    }
    g_object_unref(files);
}

void on_response(GtkNativeDialog* dialog, int response, gpointer user_data) {
    (void)dialog;
    auto* context = static_cast<DialogContext*>(user_data);
    FileDialogResult result;
    if (response == GTK_RESPONSE_ACCEPT) {
        collect_paths(context->native, result);
        result.confirmed = !result.paths.empty();
    }
    auto callback = std::move(context->callback);
    g_object_unref(context->native);
    delete context;
    if (callback) {
        callback(result);
    }
}

}  // namespace

bool SystemIntegration::show_file_dialog(GtkWidget* parent, const FileDialogOptions& options,
                                         FileDialogCallback callback) {
    if (!callback) {
        return false;
    }
    const GtkFileChooserAction action = options.save   ? GTK_FILE_CHOOSER_ACTION_SAVE
                                        : options.directory
                                            ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER
                                            : GTK_FILE_CHOOSER_ACTION_OPEN;
    GtkFileChooserNative* native =
        gtk_file_chooser_native_new(options.title.empty() ? nullptr
                                                          : std::string(options.title).c_str(),
                                    parent != nullptr ? GTK_WINDOW(parent) : nullptr, action,
                                    nullptr, nullptr);
    if (native == nullptr) {
        return false;
    }
    if (options.multi_select) {
        gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(native), TRUE);
    }
    if (!options.default_path.empty()) {
        GFile* folder = g_file_new_for_path(options.default_path.string().c_str());
        gtk_file_chooser_set_current_folder_file(GTK_FILE_CHOOSER(native), folder, nullptr);
        g_object_unref(folder);
    }
    if (options.save) {
        if (options.default_path.has_filename()) {
            gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(native),
                                              options.default_path.filename().string().c_str());
        }
    } else if (!options.directory) {
        for (const FileDialogFilter& filter : options.filters) {
            GtkFileFilter* native_filter = gtk_file_filter_new();
            gtk_file_filter_set_name(native_filter, filter.name.c_str());
            for (const std::string& pattern : filter.patterns) {
                gtk_file_filter_add_pattern(native_filter, pattern.c_str());
            }
            gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(native), native_filter);
        }
    }
    auto* context = new DialogContext{native, std::move(callback)};
    g_signal_connect(native, "response", G_CALLBACK(on_response), context);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(native));
    return true;
}

}  // namespace fns::kernel::gtk_detail
