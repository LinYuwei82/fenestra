#include "cocoa_webview.h"

namespace fns::kernel::detail {

Status CocoaWebView::perform_standard_edit(StandardEditCommand command) {
    SEL selector = nullptr;
    switch (command) {
        case StandardEditCommand::Undo:
            selector = @selector(undo:);
            break;
        case StandardEditCommand::Redo:
            selector = @selector(redo:);
            break;
        case StandardEditCommand::Cut:
            selector = @selector(cut:);
            break;
        case StandardEditCommand::Copy:
            selector = @selector(copy:);
            break;
        case StandardEditCommand::Paste:
            selector = @selector(paste:);
            break;
        case StandardEditCommand::Delete:
            selector = @selector(delete:);
            break;
        case StandardEditCommand::SelectAll:
            selector = @selector(selectAll:);
            break;
        case StandardEditCommand::None:
            return Status::InvalidArgument;
    }
    @autoreleasepool {
        // 交给响应链：WKWebView 内的编辑器会接收标准编辑 selector。
        return [NSApp sendAction:selector to:nil from:nil] ? Status::Ok : Status::Failed;
    }
}

}  // namespace fns::kernel::detail
