// 网络层工厂冒烟测试：不依赖外网，只验证实现存在与错误映射路径。
#include "fns/updater_back/http.h"

#include <cassert>
#include <memory>

#include "fns/updater_back/error.h"

int main() {
    const auto client = fns::updater_back::make_system_http_client();
    assert(client != nullptr);

    // 端口 9（discard）通常立即拒绝连接：期望 Network（真实实现）或
    // UnsupportedPlatform（降级占位），绝不能成功返回。
    const auto response =
        client->get("http://127.0.0.1:9/fenestra-http-test.bin");
    assert(!response.has_value());
    assert(response.error() == fns::updater_back::UpdateError::Network ||
           response.error() == fns::updater_back::UpdateError::UnsupportedPlatform);
    return 0;
}
