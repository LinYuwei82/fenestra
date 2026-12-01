#pragma once

// 样例共用的平台选择：按编译目标返回当前平台后端，便于同一份代码跑三平台 e2e。
#include <memory>

#include "fns/kernel/platform.h"

namespace fns::examples {

inline std::unique_ptr<::fns::kernel::Platform> make_host_platform() {
#if defined(_WIN32)
    return ::fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
    return ::fns::kernel::make_cocoa_platform();
#else
    return ::fns::kernel::make_x11_platform();
#endif
}

}  // namespace fns::examples
