#include "fns/kernel/secret_store.h"

#include <string_view>

namespace fns::kernel {
namespace {

bool valid_field(std::string_view text, std::size_t limit) noexcept {
    if (text.empty() || text.size() > limit) {
        return false;
    }
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
            return false;
        }
    }
    return true;
}

}  // namespace

Status validate_secret(const Secret& secret) noexcept {
    if (!valid_field(secret.service, 256) || !valid_field(secret.account, 256)) {
        return Status::InvalidArgument;
    }
    // Windows 凭据 blob 上限为 2560 字节；统一按该上限约束。
    if (secret.secret.size() > 2560) {
        return Status::InvalidArgument;
    }
    for (const char c : secret.secret) {
        if (static_cast<unsigned char>(c) < 0x20 && c != '\t' && c != '\n' && c != '\r') {
            return Status::InvalidArgument;
        }
    }
    return Status::Ok;
}

}  // namespace fns::kernel
