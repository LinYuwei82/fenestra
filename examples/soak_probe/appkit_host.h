#pragma once

namespace fns::soak {

// 宿主档的 AppKit 收敛：把进程降为 accessory，长跑两小时期间不抢前台焦点
// （与 tests/cocoa_window_lifetime_test.mm 同一手法）。非 Apple 平台为空操作。
void configure_appkit_background();

}  // namespace fns::soak
