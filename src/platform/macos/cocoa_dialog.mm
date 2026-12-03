// Cocoa 文件对话框实现：NSOpenPanel / NSSavePanel，sheet 或独立窗口呈现。
// 本文件按 MRC 编译（未启用 -fobjc-arc）：completion 由 AppKit 在主线程回调，
// 捕获的 FileDialogCallback 是 C++ std::function（随 block 复制），不跨线程持有
// Objective-C 对象。
#import "cocoa_dialog.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <string>
#include <utility>

#import "cocoa_text.h"

namespace fns::kernel::cocoa_detail {
namespace {

using ::cocoa_detail::to_ns;
using ::cocoa_detail::to_utf8;

// 把 "*.png" 这类扩展名模式转成 UTType；"*" 表示不过滤。
NSArray<UTType*>* content_types_for(const FileDialogOptions& options) {
    NSMutableArray<UTType*>* types = [NSMutableArray array];
    for (const FileDialogFilter& filter : options.filters) {
        for (const std::string& pattern : filter.patterns) {
            std::string extension = pattern;
            if (extension == "*") {
                continue;
            }
            if (extension.rfind("*.", 0) == 0) {
                extension.erase(0, 2);
            }
            UTType* type = [UTType typeWithFilenameExtension:to_ns(extension)];
            if (type != nil && ![types containsObject:type]) {
                [types addObject:type];
            }
        }
    }
    return types;
}

// 取消/失败路径统一 confirmed=false；确认路径按所选 URL 顺序回传。
void finish_with_urls(NSArray<NSURL*>* urls, FileDialogCallback callback) {
    FileDialogResult result;
    if (urls != nil) {
        for (NSURL* url in urls) {
            const std::string path = to_utf8(url.path);
            if (!path.empty()) {
                result.paths.emplace_back(path);
            }
        }
        result.confirmed = !result.paths.empty();
    }
    callback(result);
}

void run_open_panel(NSWindow* parent, const FileDialogOptions& options,
                    FileDialogCallback callback) {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = options.directory ? NO : YES;
    panel.canChooseDirectories = options.directory ? YES : NO;
    panel.allowsMultipleSelection = options.multi_select ? YES : NO;
    if (!options.title.empty()) {
        panel.title = to_ns(options.title);
    }
    if (!options.default_path.empty()) {
        panel.directoryURL = [NSURL fileURLWithPath:to_ns(options.default_path.string())];
    }
    if (!options.directory) {
        NSArray<UTType*>* types = content_types_for(options);
        if (types.count > 0) {
            panel.allowedContentTypes = types;
        }
    }
    void (^completion)(NSModalResponse) = ^(NSModalResponse response) {
      finish_with_urls(response == NSModalResponseOK ? panel.URLs : nil, callback);
    };
    if (parent != nil) {
        [panel beginSheetModalForWindow:parent completionHandler:completion];
    } else {
        [panel beginWithCompletionHandler:completion];
    }
}

void run_save_panel(NSWindow* parent, const FileDialogOptions& options,
                    FileDialogCallback callback) {
    NSSavePanel* panel = [NSSavePanel savePanel];
    if (!options.title.empty()) {
        panel.title = to_ns(options.title);
    }
    if (!options.default_path.empty()) {
        // 提供文件名时预填保存名并定位到所在目录；仅目录时只定位。
        if (options.default_path.has_filename()) {
            panel.directoryURL =
                [NSURL fileURLWithPath:to_ns(options.default_path.parent_path().string())];
            panel.nameFieldStringValue = to_ns(options.default_path.filename().string());
        } else {
            panel.directoryURL = [NSURL fileURLWithPath:to_ns(options.default_path.string())];
        }
    }
    NSArray<UTType*>* types = content_types_for(options);
    if (types.count > 0) {
        panel.allowedContentTypes = types;
    }
    // NSSavePanel 会按 allowedContentTypes 自动补扩展名；这里不再手动追加
    // default_extension，避免出现 "a.png.png"。
    void (^completion)(NSModalResponse) = ^(NSModalResponse response) {
      if (response == NSModalResponseOK && panel.URL != nil) {
          finish_with_urls(@[panel.URL], callback);
      } else {
          finish_with_urls(nil, callback);
      }
    };
    if (parent != nil) {
        [panel beginSheetModalForWindow:parent completionHandler:completion];
    } else {
        [panel beginWithCompletionHandler:completion];
    }
}

}  // namespace

bool show_file_dialog(NSWindow* parent, const FileDialogOptions& options,
                      FileDialogCallback callback) {
    if (!callback) {
        return false;
    }
    @autoreleasepool {
        if (options.save) {
            run_save_panel(parent, options, std::move(callback));
        } else {
            run_open_panel(parent, options, std::move(callback));
        }
    }
    return true;
}

}  // namespace fns::kernel::cocoa_detail
