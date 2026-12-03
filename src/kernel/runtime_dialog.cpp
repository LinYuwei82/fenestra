// Runtime 文件对话框转发：校验选项与线程、定位窗口后交由平台后端弹出。
#include "fns/kernel/runtime.h"

#include "fns/kernel/log.h"

namespace fns::kernel {

bool Runtime::dialog_supported() const noexcept {
    return platform_ != nullptr && platform_->dialog_supported();
}

bool Runtime::show_file_dialog(const FileDialogOptions& options, FileDialogCallback callback,
                               std::size_t index) {
    return static_cast<bool>(request_file_dialog(options, std::move(callback), index));
}

std::expected<void, CommandError> Runtime::request_file_dialog(const FileDialogOptions& options,
                                                               FileDialogCallback callback,
                                                               std::size_t index) {
    // 平台对话框与窗口同属 UI 线程；Worker 线程直接拒绝，错误码区别于参数错误。
    if (std::this_thread::get_id() != ui_thread_id_) {
        log_warn("dialog.wrong_thread",
                 "\"hint\":\"show_file_dialog must be called on the UI thread; use "
                 "FNS_COMMAND_ARGS(thread = \\\"main\\\")\"");
        return std::unexpected(CommandError{
            Status::WrongThread,
            "request_file_dialog called off the UI thread: dialogs must run on the thread that "
            "constructed Runtime; mark the command FNS_COMMAND_ARGS(thread = \"main\") or post the "
            "request through the command context runtime"});
    }
    if (!platform_) {
        return std::unexpected(CommandError{
            Status::NotSupported, "runtime has no platform backend; dialogs unavailable"});
    }
    if (!platform_->dialog_supported()) {
        return std::unexpected(
            CommandError{Status::NotSupported, "platform backend does not implement file dialogs"});
    }
    if (!valid_file_dialog_options(options)) {
        return std::unexpected(
            CommandError{Status::InvalidArgument,
                         "invalid FileDialogOptions: mode/save path/default name checks failed"});
    }
    if (!callback) {
        return std::unexpected(
            CommandError{Status::InvalidArgument, "FileDialogCallback is empty"});
    }
    Window* window = window_at(index);
    if (window == nullptr) {
        return std::unexpected(
            CommandError{Status::NotFound, "no window at index " + std::to_string(index) +
                                               "; create a window first or pass a valid index"});
    }
    // 用户确认的选中路径先登记进进程级临时放行表，再转交应用回调——
    // 回调里同步调 fs 命令时 scope 已生效。取消（confirmed=false）不登记。
    const std::shared_ptr<FsTemporaryScope> scope = fs_scope_;
    FileDialogCallback registered = [scope,
                                     cb = std::move(callback)](const FileDialogResult& result) {
        if (result.confirmed && scope && !result.paths.empty()) {
            scope->add(result.paths);
        }
        cb(result);
    };
    if (!platform_->show_file_dialog(*window, options, std::move(registered))) {
        return std::unexpected(CommandError{
            Status::Failed,
            "platform rejected the dialog request for window index " + std::to_string(index)});
    }
    return {};
}

}  // namespace fns::kernel
