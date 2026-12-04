#pragma once

#include <expected>
#include <string_view>

namespace fns::kernel {

// 内核统一状态码。平台后端未实现时返回 NotSupported；WrongThread 专指
// UI 线程亲和 API 在错误线程被调用（区别于参数错误，指引改调用方式）。
// Conflict＝乐观并发守卫拒绝（见 docs/fs-write-guard.md）；追加在末尾，
// 既有枚举序号全部保持稳定。
enum class Status {
    Ok,
    NotSupported,
    InvalidArgument,
    NotFound,
    Forbidden,
    WrongThread,
    Failed,
    Conflict,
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
        case Status::WrongThread:
            return "wrong_thread";
        case Status::Failed:
            return "failed";
        case Status::Conflict:
            return "conflict";
    }
    return "failed";
}

// 统一结果类型，避免各模块自定义错误码。
template <class T>
using Result = std::expected<T, Status>;

}  // namespace fns::kernel
