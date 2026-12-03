// GTK 文件对话框实现：GtkFileChooserNative 非阻塞弹出，response 信号回传结果。
#include "x11_system_gtk.h"

#include <gtk/gtk.h>

#include <filesystem>
#include <string>
#include <utility>

namespace fns::kernel::gtk_detail {
namespace {

// 跨 C 回调边界的上下文：持有对话框引用与用户回调，响应后整体释放。
struct DialogContext {
    GtkFileChooserNative* native = nullptr;
    FileDialogCallback callback;
    bool save = false;
    std::string default_extension;
};

// GTK 保存框不像 Windows 的 SetDefaultExtension 那样自动补扩展名：
// 用户输入的名字没有扩展名时补上，保证三平台返回的文件名一致。
void append_default_extension(const std::string& extension, FileDialogResult& result) {
    if (extension.empty()) {
        return;
    }
    for (std::filesystem::path& path : result.paths) {
        if (!path.has_extension()) {
            path += "." + extension;
        }
    }
}

// 收集当前选择；路径无法本地化（如远端 URI）时跳过该项。
// GTK3 的 gtk_file_chooser_get_files 返回 GSList*（GListModel 是 GTK4
// 的签名），取 URI 列表再经 GFile 归一为本地路径最稳。
void collect_paths(GtkFileChooserNative* native, FileDialogResult& result) {
    GSList* uris = gtk_file_chooser_get_uris(GTK_FILE_CHOOSER(native));
    for (GSList* it = uris; it != nullptr; it = g_slist_next(it)) {
        GFile* file = g_file_new_for_uri(static_cast<const gchar*>(it->data));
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
    g_slist_free_full(uris, g_free);
}

void on_response(GtkNativeDialog* dialog, int response, gpointer user_data) {
    (void)dialog;
    auto* context = static_cast<DialogContext*>(user_data);
    FileDialogResult result;
    if (response == GTK_RESPONSE_ACCEPT) {
        collect_paths(context->native, result);
        if (context->save) {
            append_default_extension(context->default_extension, result);
        }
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
    const GtkFileChooserAction action = options.save        ? GTK_FILE_CHOOSER_ACTION_SAVE
                                        : options.directory ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER
                                                            : GTK_FILE_CHOOSER_ACTION_OPEN;
    GtkFileChooserNative* native = gtk_file_chooser_native_new(
        options.title.empty() ? nullptr : std::string(options.title).c_str(),
        parent != nullptr ? GTK_WINDOW(parent) : nullptr, action, nullptr, nullptr);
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
            // 预填名同样带上默认扩展名（已有扩展名则保持原样）。
            std::string name = options.default_path.filename().string();
            if (!options.default_extension.empty() && !options.default_path.has_extension()) {
                name += "." + options.default_extension;
            }
            gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(native), name.c_str());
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
    auto* context =
        new DialogContext{native, std::move(callback), options.save, options.default_extension};
    g_signal_connect(native, "response", G_CALLBACK(on_response), context);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(native));
    return true;
}

}  // namespace fns::kernel::gtk_detail
