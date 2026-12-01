// 系统钥匙串：参数校验与平台转发（使用假平台，不触碰真实凭据库）。
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/secret_store.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::Runtime;
using fns::kernel::Secret;
using fns::kernel::Status;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;

// 内存假平台：只验证转发与校验，不接触系统钥匙串。
class FakePlatform final : public Platform {
   public:
    PlatformInfo info() const override { return {"fake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        return std::unexpected(Status::NotSupported);
    }
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::unexpected(Status::NotSupported);
    }
    int run() override { return 0; }
    void quit() override {}
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }

    bool secret_write(const Secret& secret) override {
        values_[secret.service + "/" + secret.account] = secret.secret;
        return true;
    }
    std::optional<std::string> secret_read(std::string_view service,
                                           std::string_view account) const override {
        const auto found = values_.find(std::string(service) + "/" + std::string(account));
        if (found == values_.end()) {
            return std::nullopt;
        }
        return found->second;
    }
    bool secret_delete(std::string_view service, std::string_view account) override {
        values_.erase(std::string(service) + "/" + std::string(account));
        return true;
    }

   private:
    std::map<std::string, std::string> values_;
};

void check_validation() {
    CHECK(fns::kernel::validate_secret(Secret{"app", "token", "s3cret"}) == Status::Ok);
    CHECK(fns::kernel::validate_secret(Secret{"", "token", "s3cret"}) ==
          Status::InvalidArgument);
    CHECK(fns::kernel::validate_secret(Secret{"app", "", "s3cret"}) ==
          Status::InvalidArgument);
    CHECK(fns::kernel::validate_secret(Secret{"ap\np", "token", "s3cret"}) ==
          Status::InvalidArgument);
    CHECK(fns::kernel::validate_secret(Secret{"app", "token", std::string(2561, 'x')}) ==
          Status::InvalidArgument);
    CHECK(fns::kernel::validate_secret(Secret{"app", "token", std::string(2560, 'x')}) ==
          Status::Ok);
    // 空密钥允许（等价于清空），但字段本身必须合法。
    CHECK(fns::kernel::validate_secret(Secret{"app", "token", ""}) == Status::Ok);
}

void check_null_platform() {
    auto platform = fns::kernel::make_null_platform();
    CHECK(!platform->secret_write(Secret{"app", "token", "s3cret"}));
    CHECK(!platform->secret_read("app", "token").has_value());
    CHECK(!platform->secret_delete("app", "token"));
}

void check_runtime() {
    fns::kernel::RuntimeConfig config;
    config.start_url = "about:blank";
    Runtime runtime(std::move(config), std::make_unique<FakePlatform>());

    CHECK(runtime.set_secret(Secret{"app", "token", "s3cret"}));
    CHECK(runtime.secret("app", "token") == std::optional<std::string>("s3cret"));
    CHECK(!runtime.secret("app", "missing").has_value());

    // 非法字段在进入平台前被拒绝。
    CHECK(!runtime.set_secret(Secret{"", "token", "s3cret"}));
    CHECK(!runtime.set_secret(Secret{"app", "token", std::string(2561, 'x')}));

    CHECK(runtime.delete_secret("app", "token"));
    CHECK(!runtime.secret("app", "token").has_value());
}

}  // namespace

int main() {
    check_validation();
    check_null_platform();
    check_runtime();

    if (g_failures != 0) {
        std::fprintf(stderr, "secret_store_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("secret_store_test: ALL PASS\n");
    return 0;
}
