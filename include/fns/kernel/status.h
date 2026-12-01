#pragma once

#include <expected>
#include <string_view>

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

// 状态码的稳定文本名：用于日志与 IPC Error 帧 payload，前端映射为 Error.code。
constexpr std::string_view status_name(Status status) noexcept {
    switch (status) {
        case Status::Ok:
            return "ok";
        case Status::NotSupported:
            return "not_supported";
        case Status::InvalidArgument:
            return "invalid_argument";
        case Status::NotFound:
            return "not_found";
        case Status::Forbidden:
            return "forbidden";
        case Status::Failed:
            return "failed";
    }
    return "failed";
}

// 统一结果类型，避免各模块自定义错误码。
template <class T>
using Result = std::expected<T, Status>;

}  // namespace fns::kernel
