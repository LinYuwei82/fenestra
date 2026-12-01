#include "fns/kernel/notification.h"

#include <string_view>

namespace fns::kernel {
namespace {

bool has_control_character(std::string_view text) noexcept {
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool valid_notification(const Notification& notification) noexcept {
    if (notification.title.empty()) {
        return false;
    }
    return !has_control_character(notification.title) &&
           !has_control_character(notification.body) &&
           !has_control_character(notification.accessible_name);
}

}  // namespace fns::kernel
