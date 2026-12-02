#include "win32_webview.h"

namespace fns::kernel::detail {

Status Win32WebView::perform_standard_edit(StandardEditCommand command) {
    if (webview_ == nullptr) {
        return Status::Failed;
    }
    const wchar_t* script = nullptr;
    switch (command) {
        case StandardEditCommand::Undo:
            script = L"document.execCommand('undo')";
            break;
        case StandardEditCommand::Redo:
            script = L"document.execCommand('redo')";
            break;
        case StandardEditCommand::Cut:
            script = L"document.execCommand('cut')";
            break;
        case StandardEditCommand::Copy:
            script = L"document.execCommand('copy')";
            break;
        case StandardEditCommand::Paste:
            script = L"document.execCommand('paste')";
            break;
        case StandardEditCommand::Delete:
            script = L"document.execCommand('delete')";
            break;
        case StandardEditCommand::SelectAll:
            script = L"document.execCommand('selectAll')";
            break;
        case StandardEditCommand::None:
            return Status::InvalidArgument;
    }
    return SUCCEEDED(webview_->ExecuteScript(script, nullptr)) ? Status::Ok : Status::Failed;
}

}  // namespace fns::kernel::detail
