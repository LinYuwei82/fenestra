#include "cocoa_webview.h"

#include <string>
#include <utility>
#include <vector>

#include "cocoa_text.h"

@implementation FnsDragWebView

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    if (self.on_files_dropped != nil) {
        NSPasteboard* pasteboard = sender.draggingPasteboard;
        NSArray<NSURL*>* urls =
            [pasteboard readObjectsForClasses:@[ NSURL.class ]
                                      options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
        NSMutableArray<NSString*>* paths = [NSMutableArray array];
        for (NSURL* url in urls) {
            if (url.isFileURL && url.path.length > 0) {
                [paths addObject:url.path];
            }
        }
        if (paths.count > 0) {
            self.on_files_dropped(paths);
        }
    }
    return [super performDragOperation:sender];
}

@end

namespace fns::kernel::detail {

Status CocoaWebView::set_file_drop_handler(FileDropCallback callback) {
    if (webview_ == nil) {
        return Status::Failed;
    }
    drop_cb_ = std::move(callback);
    FnsDragWebView* view = (FnsDragWebView*)webview_;
    if (!drop_cb_) {
        view.on_files_dropped = nil;
        return Status::Ok;
    }
    view.on_files_dropped = ^(NSArray<NSString*>* paths) {
      if (!drop_cb_) {
          return;
      }
      std::vector<std::string> result;
      result.reserve(paths.count);
      for (NSString* path in paths) {
          result.push_back(cocoa_detail::to_utf8(path));
      }
      drop_cb_(std::move(result));
    };
    return Status::Ok;
}

}  // namespace fns::kernel::detail
