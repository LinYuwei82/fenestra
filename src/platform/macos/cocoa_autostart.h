#pragma once

// Cocoa 开机自启（#8 WP2）：SMAppService.mainApp 登录项（macOS 13+）。
// 设计 §3.2：macOS 12 及以下返回 NotSupported，无 legacy 回落（LaunchAgent
// 手写路径不在本 WP 口径）。调用须主线程——Runtime 侧 exec_on=Main 与
// WrongThread 守卫收口，后端再自检一次线程并如实作答。
// SMAppService 对主应用没有带参拉起能力：extra_args 在 mac 上被忽略
// （与 platform.h 契约一致，如实分档、不静默假装有参数）。
// 本文件只在 macOS 编译。
#include <optional>
#include <string_view>

#include "fns/kernel/status.h"

namespace fns::kernel::cocoa_detail {

// 系统版本闸口：macOS 13+ 才有 SMAppService。
bool autostart_supported();

// register / unregister（幂等：重复 register 回 Ok；unregister 未注册项
// 同样视为成功）。非主线程调用返回 WrongThread，不跨线程偷偷派发。
Status autostart_set(bool enable, std::string_view extra_args);

// 回读 SMAppService 真状态（SDK 枚举：NotRegistered/Enabled/RequiresApproval/
// NotFound）：Enabled → true；RequiresApproval → true（已登记、等待用户在
// 「系统设置 → 登录项」批准，能否拉起取决于批准——如实报「已登记」，语义进
// 契约注释）；NotRegistered / NotFound → false；非主线程或未知状态 → nullopt。
std::optional<bool> autostart_enabled();

}  // namespace fns::kernel::cocoa_detail
