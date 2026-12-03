#pragma once

// Cocoa 退出确认框构造：把文案映射到 NSAlert 按钮，供真机回归测试检查
// 按钮数量与顺序（不进入 runModal）。
#import <Cocoa/Cocoa.h>

#include "fns/kernel/platform.h"

namespace fns::kernel::cocoa_detail {

// with_save=true 时构造「保存 / 不保存 / 取消」三按钮；false 时构造
// 「确认 / 取消」二按钮。调用方负责释放返回的 NSAlert。
NSAlert* make_quit_alert(const ConfirmDialogOptions& options, bool with_save);

}  // namespace fns::kernel::cocoa_detail
