#pragma once

// Cocoa 文件对话框：NSOpenPanel / NSSavePanel 的薄封装，回调在主线程触发。
#import <Cocoa/Cocoa.h>

#include "fns/kernel/dialog.h"

namespace fns::kernel::cocoa_detail {

// 弹出文件对话框；parent 为 nil 时以独立窗口呈现。受理后回调恰触发一次，
// 取消/失败时 confirmed=false 且 paths 为空。
bool show_file_dialog(NSWindow* parent, const FileDialogOptions& options,
                      FileDialogCallback callback);

}  // namespace fns::kernel::cocoa_detail
