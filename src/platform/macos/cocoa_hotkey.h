#pragma once

// Cocoa 全局快捷键（#8 WP1）：CGEventTap 会话级键盘监听实现。独立于
// cocoa_platform.mm（后者只留三行转发 override），避免后者逼近 500 行门槛。
//
// 语义要点（详见 docs/api.md 快捷键节）：
// - 事件注入依赖辅助功能权限：未授权时 register 返回 Status::Forbidden，
//   绝不假成功；
// - CGEventTap 是旁路监听，系统层面无法探测其他进程的“占用”，
//   多应用注册同一组合会同时触发（与 Win/X11 抓取式语义的已知差异）；
// - tap 回调现场禁止阻塞：回调只做匹配与 on_hit 直调，切线程由
//   Runtime 派发闭包（platform().post）负责（裁决点 A②）；
// - 按键自动重复（autorepeat）在回调内过滤，重复不触发。

#include <functional>
#include <string_view>

#include "fns/kernel/status.h"

namespace fns::kernel::cocoa_detail {

bool hotkey_supported();
Status register_hotkey(std::string_view id, std::string_view combo, std::function<void()> on_hit);
bool unregister_hotkey(std::string_view id);

}  // namespace fns::kernel::cocoa_detail
