#include "x11_webview.h"

namespace fns::kernel::detail {

Status GtkWebView::perform_standard_edit(StandardEditCommand command) {
    if (web_ == nullptr) {
        return Status::Failed;
    }
    const char* name = nullptr;
    switch (command) {
        case StandardEditCommand::Undo:
            name = "Undo";
            break;
        case StandardEditCommand::Redo:
            name = "Redo";
            break;
        case StandardEditCommand::Cut:
            name = "Cut";
            break;
        case StandardEditCommand::Copy:
            name = "Copy";
            break;
        case StandardEditCommand::Paste:
            name = "Paste";
            break;
        case StandardEditCommand::Delete:
            name = "Delete";
            break;
        case StandardEditCommand::SelectAll:
            name = "SelectAll";
            break;
        case StandardEditCommand::None:
            return Status::InvalidArgument;
    }
    webkit_web_view_execute_editing_command(WEBKIT_WEB_VIEW(web_), name);
    return Status::Ok;
}

}  // namespace fns::kernel::detail
