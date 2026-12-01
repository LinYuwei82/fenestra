#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "fns/kernel/status.h"

namespace fns::kernel {

// 凭据条目：service/account 组合定位，secret 为明文（由系统钥匙串加密保存）。
struct Secret {
    std::string service;
    std::string account;
    std::string secret;
};

// 纯校验 service/account/secret 的格式与长度。合法返回 Ok。
// 不访问任何系统 API，便于测试。
Status validate_secret(const Secret& secret) noexcept;

}  // namespace fns::kernel
