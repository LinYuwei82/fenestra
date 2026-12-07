// v2 错误码表回归：证明「每个枚举项都有独立文案、越界项仍报 unknown、诊断串只在应有的
// 条目上出现」，而不是靠人肉数条目。
#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "fns/crypto/signature.h"
#include "fns/updater/error.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::updater::UpdateError;

// 枚举全集由 None..kLast 的数值连续性界定；漏一项会在越界断言处暴露。
std::vector<UpdateError> all_codes() {
    std::vector<UpdateError> codes;
    for (auto value = static_cast<int>(UpdateError::None); value <= static_cast<int>(UpdateError::kLast);
         ++value) {
        codes.push_back(static_cast<UpdateError>(value));
    }
    return codes;
}

}  // namespace

int main() {
    const auto codes = all_codes();
    CHECK(codes.size() >= 20);  // 反向锚：枚举被整段截断时此项先红

    // 1) 每项都有非空文案，且互不相同。
    std::vector<std::string> names;
    for (const auto code : codes) {
        const auto text = fns::updater::to_string(code);
        CHECK(!text.empty());
        CHECK(text != "unknown");
        names.emplace_back(text);
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        for (std::size_t j = i + 1; j < names.size(); ++j) {
            CHECK(names[i] != names[j]);
        }
    }

    // 2) 越界值仍走收尾分支（证明上面那张表是穷举而非 default 兜底）。
    CHECK(fns::updater::to_string(static_cast<UpdateError>(255)) == "unknown");

    // 3) 诊断串只在「带排查说明的那几条」上出现，其余为空。这张清单与 error.h 的
    //    error_detail switch 互为锚：新增有诊断的错误码必须同步登记，漏一条本项即红。
    const std::vector<UpdateError> documented = {
        UpdateError::CursorVersionMissing, UpdateError::UnsupportedSchema,
        UpdateError::NotExecutable,        UpdateError::ApplyVerifyFailed,
        UpdateError::InsecureTransport,    UpdateError::AuthFailed,
        UpdateError::PackageUntrusted,
    };
    for (const auto code : documented) {
        CHECK(!fns::updater::error_detail(code).empty());
    }
    for (const auto code : codes) {
        const bool has_documented =
            std::find(documented.begin(), documented.end(), code) != documented.end();
        CHECK(fns::updater::error_detail(code).empty() == !has_documented);
    }

    // 3.1) 降维兼容轮新增的三条码各自独立（Simple 档的三种拒绝不能撞文案）。
    CHECK(fns::updater::to_string(UpdateError::InsecureTransport) == "insecure transport");
    CHECK(fns::updater::to_string(UpdateError::AuthFailed) == "auth failed");
    CHECK(fns::updater::to_string(UpdateError::PackageUntrusted) == "package untrusted");

    // 4) crypto → updater 的映射单向且两值都有落点。
    CHECK(fns::updater::from_crypto_error(fns::crypto::CryptoError::InvalidKey) ==
          UpdateError::InvalidKey);
    CHECK(fns::updater::from_crypto_error(fns::crypto::CryptoError::CryptoUnavailable) ==
          UpdateError::CryptoUnavailable);
    CHECK(fns::updater::from_crypto_error(static_cast<fns::crypto::CryptoError>(9)) ==
          UpdateError::CryptoUnavailable);

    std::printf("error_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
