#pragma once

// X11/Linux 开机自启（#8 WP2）：XDG autostart 规范的
// ~/.config/autostart/<app_id>.desktop（或 $XDG_CONFIG_HOME 覆盖）。
// 设计口径：
// - 纯文件操作、不需要 display 连接（Wayland 会话下同样只是写文件，但
//   #8 的 Linux 口径＝X11，不在本后端额外承诺 Wayland 拉起效果）；
// - 写入＝临时文件 + rename 原子替换（StateStore::save 同款纪律），不留半写；
// - enable=false 删除文件，文件不存在视为成功（幂等，卸载零残余）；
// - enabled() 回读文件真状态：存在且 Exec 指向本进程 exe 才为 true。
// 本文件只在 Linux（GTK 真实后端）编译。
#include <optional>
#include <string>
#include <string_view>

#include "fns/kernel/status.h"

namespace fns::kernel::gtk_detail {

class XdgAutostart {
   public:
    // 应用标识注入（Runtime::initialize 经 Platform::configure_autostart）。
    // 空值或含路径分隔/控制字符＝未注入/非法：set 回 InvalidArgument、
    // enabled 回 nullopt，不落地任何文件。
    void set_app_id(std::string_view app_id) { app_id_ = std::string(app_id); }

    // autostart 目录约定在所有 X11 桌面会话可用（HOME 缺失属异常环境，
    // 由 set 如实报错，不在 supported() 谎报能力）。
    bool supported() const noexcept { return true; }

    // 覆盖写桌面项（含 extra_args 拼进 Exec）或删除；均幂等。
    Status set(bool enable, std::string_view extra_args) const;

    // 回读桌面项真状态；文件不存在＝false，app_id 非法/读取异常＝nullopt。
    std::optional<bool> enabled() const;

   private:
    std::string app_id_;
};

}  // namespace fns::kernel::gtk_detail
