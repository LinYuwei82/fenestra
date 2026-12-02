// Runtime 文件对话框转发：校验选项与线程、定位窗口后交由平台后端弹出。
#include "fns/kernel/runtime.h"

#include "fns/kernel/log.h"

namespace fns::kernel {

bool Runtime::dialog_supported() const noexcept {
    return platform_ != nullptr && platform_->dialog_supported();
}

bool Runtime::show_file_dialog(const FileDialogOptions& options, FileDialogCallback callback,
                               std::size_t index) {
    // 平台对话框与窗口同属 UI 线程；Worker 线程直接拒绝，避免静默失败。
    if (std::this_thread::get_id() != ui_thread_id_) {
        log_warn("dialog.wrong_thread",
                 "\"hint\":\"show_file_dialog must be called on the UI thread; use "
                 "FNS_COMMAND_ARGS(thread = \\\"main\\\")\"");
        return false;
    }
    if (!valid_file_dialog_options(options) || !callback || !platform_) {
        return false;
    }
    Window* window = window_at(index);
    if (window == nullptr) {
        return false;
    }
    return platform_->show_file_dialog(*window, options, std::move(callback));
}

}  // namespace fns::kernel
