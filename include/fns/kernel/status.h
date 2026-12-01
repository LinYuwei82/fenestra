#pragma once

#include <expected>

namespace fns::kernel {

// 内核统一状态码。平台后端未实现时返回 NotSupported。
enum class Status {
    Ok,
    NotSupported,
    InvalidArgument,
    NotFound,
    Forbidden,
    Failed,
};

// 统一结果类型，避免各模块自定义错误码。
template <class T>
using Result = std::expected<T, Status>;

}  // namespace fns::kernel
