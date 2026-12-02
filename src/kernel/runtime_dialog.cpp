// Runtime 文件对话框转发：校验选项、定位窗口后交由平台后端弹出。
#include "fns/kernel/runtime.h"

namespace fns::kernel {

bool Runtime::dialog_supported() const noexcept {
    return platform_ != nullptr && platform_->dialog_supported();
}

bool Runtime::show_file_dialog(const FileDialogOptions& options, FileDialogCallback callback,
                               std::size_t index) {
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
