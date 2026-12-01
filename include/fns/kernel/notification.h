#pragma once

#include <string>

namespace fns::kernel {

// 系统通知内容：标题必填，正文可空。silent 为真时不播放提示音（平台支持时）。
struct Notification {
    std::string title;
    std::string body;
    bool silent = false;
};

// 纯校验：标题非空且不含控制字符。不访问任何系统 API，便于测试。
bool valid_notification(const Notification& notification) noexcept;

}  // namespace fns::kernel
