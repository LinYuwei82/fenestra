#include "cocoa_webview.h"

#include <string>
#include <string_view>
#include <utility>

#include "cocoa_text.h"

namespace fns::kernel::detail {

bool CocoaWebView::export_pdf(std::string_view path, PdfExportCallback callback) {
    if (webview_ == nil || path.empty()) {
        return false;
    }
    @autoreleasepool {
        if (@available(macOS 11.0, *)) {
            NSString* target = cocoa_detail::to_ns(path);
            PdfExportCallback retained = std::move(callback);
            [webview_ createPDFWithConfiguration:nil
                               completionHandler:^(NSData* data, NSError* error) {
                                 PdfExportResult result;
                                 if (error != nil || data == nil) {
                                     result.ok = false;
                                     result.error =
                                         error != nil
                                             ? cocoa_detail::to_utf8(error.localizedDescription)
                                             : std::string("pdf_empty");
                                 } else if ([data writeToFile:target atomically:YES] == NO) {
                                     result.ok = false;
                                     result.error = "write_failed";
                                 } else {
                                     result.ok = true;
                                 }
                                 if (retained) {
                                     retained(result);
                                 }
                               }];
            return true;
        }
        return false;
    }
}

}  // namespace fns::kernel::detail
