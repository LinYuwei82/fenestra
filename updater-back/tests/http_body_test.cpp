// 回归：完整下载响应（状态码 + body）必须在调用线程读取。
// 崩溃根因是 MRC 下 completion handler 写入 __block ObjC 对象不 retain，
// 回调的 autorelease pool 回收后 Worker 线程再读 body 即 use-after-free。
// 本测试用本地 HTTP 服务提供真实 body，并在 Worker 线程调用同步 get，
// 反复校验返回的 std::string 内容完整——跨线程不再依赖任何 ObjC 对象。
// 本地回环服务与 http_stream_test 共用 local_http_server（见 issue #13）。
#include "local_http_server.h"

#include "fns/updater_back/http.h"

#include <cstdio>
#include <expected>
#include <string>
#include <thread>

namespace {

using fns_test_support::LocalHttpServer;

}  // namespace

int main() {
    // 带高位字节的大 body：既能覆盖分块读取，也能暴露截断/悬垂读取。
    std::string expected;
    expected.reserve(256 * 1024);
    for (std::size_t i = 0; i < 256 * 1024; ++i) {
        expected.push_back(static_cast<char>((i * 31) % 251));
    }

    LocalHttpServer server(expected);
    if (!server.ok()) {
        std::fprintf(stderr, "http_body: 本地 HTTP 服务启动失败\n");
        return 1;
    }

    const auto client = fns::updater_back::make_system_http_client();
    if (client == nullptr) {
        std::fprintf(stderr, "http_body: make_system_http_client 返回空\n");
        return 1;
    }

    constexpr int kIterations = 24;
    for (int i = 0; i < kIterations; ++i) {
        std::expected<fns::updater_back::HttpResponse, fns::updater_back::UpdateError> result =
            std::unexpected(fns::updater_back::UpdateError::Network);
        // 在 Worker 线程调用同步 get：返回后在这里读取 status/body。
        std::thread worker([&] { result = client->get(server.url()); });
        worker.join();

        if (!result) {
            if (result.error() == fns::updater_back::UpdateError::UnsupportedPlatform) {
                std::puts("http_body: 跳过（平台未提供 HTTP 实现）");
                return 0;
            }
            std::fprintf(stderr, "http_body: 第 %d 次请求失败\n", i);
            return 1;
        }
        if (result->status != 200) {
            std::fprintf(stderr, "http_body: 第 %d 次状态码为 %d\n", i, result->status);
            return 1;
        }
        if (result->body != expected) {
            std::fprintf(stderr, "http_body: 第 %d 次 body 不完整（%zu / %zu 字节）\n", i,
                         result->body.size(), expected.size());
            return 1;
        }
    }
    return 0;
}
