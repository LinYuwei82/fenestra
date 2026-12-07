// v2 网络抽象层契约回归：只测本层真正拥有的东西——UpdateError 映射与
// get_stream 默认退回实现（Fake 只实现 get 即可跑通流式接口）。
// 系统实现（WinHTTP／NSURLSession／libcurl）的行为由 WP-4 的下载用例覆盖。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/updater/http.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::updater::HttpClient;
using fns::updater::HttpResponse;
using fns::updater::UpdateError;

// 完整构造响应：headers/truncated 显式给值，避免聚合初始化的缺字段告警。
HttpResponse make_response(int status, std::string body) {
    HttpResponse response;
    response.status = status;
    response.body = std::move(body);
    return response;
}

// 只实现 get()：以此证明默认 get_stream 退回面存在且可用（Fake 无需写流式分支）。
class FakeClient final : public HttpClient {
   public:
    FakeClient(HttpResponse response, UpdateError error)
        : response_(std::move(response)), error_(error) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        ++get_calls;
        if (fail_with_error_) {
            return std::unexpected(error_);
        }
        return response_;
    }

    bool fail_with_error_ = false;
    int get_calls = 0;

   private:
    HttpResponse response_;
    UpdateError error_;
};

// 记录交付内容，并可指令性地在第 N 块返回 false（模拟接收方要求中止）。
// 块视图只在回调期间有效（响应体随 get_stream 返回析构），故必须在回调内拷出字节，
// 留存 span 本身＝悬垂读，比较结果不可信。
class Recorder {
   public:
    std::string data;  // 各块按序拼接
    int calls = 0;

    fns::kernel::HttpChunkSink sink() {
        return [this](std::span<const std::byte> bytes) {
            ++calls;
            data.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            return !abort_at.has_value() || calls != *abort_at;
        };
    }

    std::optional<int> abort_at;
};

}  // namespace

int main() {
    // 1) HttpError → UpdateError 方向固定。
    CHECK(fns::updater::to_string(UpdateError::Network) == "network");
    CHECK(fns::updater::to_string(UpdateError::Cancelled) == "cancelled");
    CHECK(fns::updater::to_string(UpdateError::UnsupportedPlatform) == "unsupported platform");

    // 2) 200 ＋ 非空体＝整块交付一次，内容逐字一致。
    {
        FakeClient client(make_response(200, "abcdefgh"), UpdateError::Network);
        Recorder rec;
        auto result = client.get_stream(fns::updater::StreamRequest{"https://example.test/pkg"}, rec.sink());
        CHECK(result.has_value());
        CHECK(rec.calls == 1);
        CHECK(rec.data.size() == 8);
        CHECK(rec.data == "abcdefgh");
        CHECK(client.get_calls == 1);
    }

    // 3) 空体＝成功但零交付（下载层据此判 SizeMismatch，不由网络层伪造块）。
    {
        FakeClient client(make_response(200, ""), UpdateError::Network);
        Recorder rec;
        CHECK(client.get_stream(fns::updater::StreamRequest{"https://example.test/empty"}, rec.sink()).has_value());
        CHECK(rec.calls == 0);
    }

    // 4) 非 200＝HttpStatus 且零交付（不得把错误页 body 当包体）。
    {
        FakeClient client(make_response(404, "<html>not found</html>"), UpdateError::Network);
        Recorder rec;
        auto result = client.get_stream(fns::updater::StreamRequest{"https://example.test/missing"}, rec.sink());
        CHECK(!result.has_value());
        CHECK(result.error() == UpdateError::HttpStatus);
        CHECK(rec.calls == 0);
    }

    // 5) get() 自身失败＝原样透传，不得改写成 HttpStatus。
    {
        FakeClient client(make_response(200, "x"), UpdateError::Network);
        client.fail_with_error_ = true;
        Recorder rec;
        auto result = client.get_stream(fns::updater::StreamRequest{"https://example.test/down"}, rec.sink());
        CHECK(!result.has_value());
        CHECK(result.error() == UpdateError::Network);
        CHECK(rec.calls == 0);
    }

    // 6) sink 返回 false＝Cancelled，且调用之后不再交付任何块。
    {
        FakeClient client(make_response(200, "abcdefgh"), UpdateError::Network);
        Recorder rec;
        rec.abort_at = 1;
        auto result = client.get_stream(fns::updater::StreamRequest{"https://example.test/pkg"}, rec.sink());
        CHECK(!result.has_value());
        CHECK(result.error() == UpdateError::Cancelled);
        CHECK(rec.calls == 1);
    }

    // 7) 进入前已请求停止＝直接 Cancelled，一次 get 都不发生（反向锚：
    //    若取消检查被删，get_calls 会变 1 且本项先红）。
    {
        FakeClient client(make_response(200, "abcdefgh"), UpdateError::Network);
        Recorder rec;
        std::stop_source source;
        source.request_stop();
        auto result = client.get_stream(fns::updater::StreamRequest{"https://example.test/pkg"}, rec.sink(),
                                        source.get_token());
        CHECK(!result.has_value());
        CHECK(result.error() == UpdateError::Cancelled);
        CHECK(client.get_calls == 0);
        CHECK(rec.calls == 0);
    }

    // 8) 退回实现也必须发 on_head：下载层靠它区分 206／200，缺这次回调＝续传判定失效。
    {
        HttpResponse response = make_response(206, "abcdefgh");
        response.headers.push_back({"Content-Range", "bytes 4-11/12"});
        FakeClient client(std::move(response), UpdateError::Network);
        Recorder rec;
        int head_status = 0;
        std::string head_value;
        auto request = fns::updater::StreamRequest{"https://example.test/range"};
        request.on_head = [&](int status, const std::vector<fns::updater::HttpHeaderEntry>& headers) {
            head_status = status;
            for (const auto& entry : headers) {
                if (entry.name == "Content-Range") {
                    head_value = entry.value;
                }
            }
            // 头回调必须先于任何块交付（否则已写入的字节无法判归）。
            CHECK(rec.calls == 0);
        };
        CHECK(client.get_stream(request, rec.sink()).has_value());
        CHECK(head_status == 206);
        CHECK(head_value == "bytes 4-11/12");
        CHECK(rec.calls == 1);
    }

    // 9) 非 2xx 时 on_head 仍发一次、且零交付（416 的处置依赖「看得见状态码」）。
    {
        FakeClient client(make_response(416, "<html>range out</html>"), UpdateError::Network);
        Recorder rec;
        int head_calls = 0;
        auto request = fns::updater::StreamRequest{"https://example.test/416"};
        request.on_head = [&](int, const std::vector<fns::updater::HttpHeaderEntry>&) {
            ++head_calls;
        };
        auto result = client.get_stream(request, rec.sink());
        CHECK(!result.has_value());
        CHECK(result.error() == UpdateError::HttpStatus);
        CHECK(head_calls == 1);
        CHECK(rec.calls == 0);
    }

    // 10) 系统客户端可构造（平台缺实现时返回占位对象，调用侧按 UnsupportedPlatform 处理）。
    CHECK(fns::updater::make_system_http_client() != nullptr);

    std::printf("http_iface_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
