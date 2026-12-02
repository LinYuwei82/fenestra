#pragma once

// macOS 深链接 AppleEvent 处理：kAEGetURL 的安装/卸载与 scheme 前缀过滤。
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/status.h"

namespace fns::kernel::cocoa_detail {

// 注册 kAEGetURL 处理目标；scheme 非空且 handler 有效时返回 Ok，否则 InvalidArgument。
// 命中的 URL 以大小写不敏感的 scheme 前缀过滤后交给 handler，在主线程触发。
Status install_deep_link_target(std::string_view scheme,
                                std::function<void(std::string_view)> handler);

// 卸载处理目标并清空回调；未安装时为空操作。
void uninstall_deep_link_target();

// 注册 kAEOpenDocuments 处理目标；Finder 双击 / open -a 的文档路径批量交给 handler。
// handler 为空时返回 InvalidArgument。
Status install_file_open_target(std::function<void(std::vector<std::string>)> handler);

// 卸载文件打开处理目标并清空回调；未安装时为空操作。
void uninstall_file_open_target();

}  // namespace fns::kernel::cocoa_detail
