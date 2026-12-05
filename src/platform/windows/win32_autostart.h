#pragma once

// Win32 开机自启（#8 WP2）：HKCU\Software\Microsoft\Windows\CurrentVersion\Run
// 值名＝app_id、数据＝"<exe 全路径>" extra_args。无进程内状态缓存——enabled
// 一律回读注册表真值（用户手动删除 / GPO 清杀后必须如实反映，设计 §3.2）。
// 本文件只在 Windows 编译（CI 覆盖）。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <optional>
#include <string>
#include <string_view>

#include "fns/kernel/status.h"

namespace fns::kernel::win32_detail {

class AutostartRegistry {
   public:
    // 应用标识注入（Runtime::initialize 经 Platform::configure_autostart 传入）。
    // 空值＝未注入：set 返回 InvalidArgument、enabled 返回 nullopt。
    void set_app_id(std::string_view app_id) { app_id_ = std::string(app_id); }

    // HKCU Run 键在所有 Windows 桌面会话可用，无前置权限要求；企业策略
    // 可能在登录后清杀该项——属「set 成功 ≠ 一定拉起」契约，非能力缺失。
    bool supported() const noexcept { return true; }

    // 幂等写入：enable=true 覆盖（RegCreateKeyExW + RegSetValueExW），
    // enable=false 删除（RegDeleteKeyValueW，值不存在视为成功）。
    Status set(bool enable, std::string_view extra_args) const;

    // 真状态回读：值存在且数据指向本进程 exe（大小写不敏感）才为 true；
    // 存在但指向别的 exe（同名应用换装/搬移）如实报 false，不改写不隐瞒。
    // app_id 未注入或注册表读取异常返回 nullopt。
    std::optional<bool> enabled() const;

   private:
    std::string app_id_;
};

}  // namespace fns::kernel::win32_detail
